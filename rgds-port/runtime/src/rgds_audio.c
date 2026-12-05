#include "rgds_audio.h"
#include "rgds_memory.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Acmd opcode & flag constants (N64 aspMain ABI) ---- */

#define RGDS_ACMD_SPNOOP        0u
#define RGDS_ACMD_ADPCM         1u
#define RGDS_ACMD_CLEARBUFF     2u
#define RGDS_ACMD_UNK3          3u
#define RGDS_ACMD_ADDMIXER      4u
#define RGDS_ACMD_RESAMPLE      5u
#define RGDS_ACMD_RESAMPLE_ZOH  6u
#define RGDS_ACMD_FILTER        7u
#define RGDS_ACMD_SETBUFF       8u
#define RGDS_ACMD_DUPLICATE     9u
#define RGDS_ACMD_DMEMMOVE      10u
#define RGDS_ACMD_LOADADPCM     11u
#define RGDS_ACMD_MIXER         12u
#define RGDS_ACMD_INTERLEAVE    13u
#define RGDS_ACMD_HILOGAIN      14u
#define RGDS_ACMD_SETLOOP       15u
#define RGDS_ACMD_INTERL        17u
#define RGDS_ACMD_ENVSETUP1     18u
#define RGDS_ACMD_ENVMIXER      19u
#define RGDS_ACMD_LOADBUFF      20u
#define RGDS_ACMD_SAVEBUFF      21u
#define RGDS_ACMD_ENVSETUP2     22u
#define RGDS_ACMD_S8DEC         23u
#define RGDS_ACMD_UNK19         25u

#define RGDS_A_INIT             0x01u
#define RGDS_A_LOOP             0x02u

#define RGDS_ROUND_UP_64(v)     (((v) + 63) & ~63)
#define RGDS_ROUND_UP_32(v)     (((v) + 31) & ~31)
#define RGDS_ROUND_UP_16(v)     (((v) + 15) & ~15)
#define RGDS_ROUND_UP_8(v)      (((v) + 7) & ~7)
#define RGDS_ROUND_DOWN_16(v)   ((v) & ~0xF)

#define RGDS_DMEM_SIZE          0x1000u
#define RGDS_DMEM_SLACK         0x2000u
#define RGDS_DMEM_LEN(n)        ((uint32_t)(n) > RGDS_DMEM_SIZE ? RGDS_DMEM_SIZE : (uint32_t)(n))

/* ---- Global observability counters (banana_audio.c compatibility) ---- */

int gPortAudioMargin = RGDS_AUDIO_DEFAULT_MARGIN;
uint32_t gPortPerfAudioUnderruns = 0u;
uint32_t gPortPerfAudioDrops = 0u;
volatile int gPortAudioResync = 0;

/* ---- RSP DMEM & microcode state (adapted from audio_microcode.c) ---- */

typedef int16_t rgds_adpcm_state_t[16];

static union {
    int16_t as_s16[(RGDS_DMEM_SLACK + RGDS_DMEM_SIZE + RGDS_DMEM_SLACK) / 2u];
    uint8_t as_u8[RGDS_DMEM_SLACK + RGDS_DMEM_SIZE + RGDS_DMEM_SLACK];
} g_dmem;

#define BUF_U8(a)  (g_dmem.as_u8 + RGDS_DMEM_SLACK + ((uint32_t)(a) & (RGDS_DMEM_SIZE - 1u)))
#define BUF_S16(a) ((int16_t*)BUF_U8((uint32_t)(a) & ~1u))

static struct {
    uint16_t in;
    uint16_t out;
    uint16_t nbytes;
    uint16_t vol[2];
    uint16_t rate[2];
    uint16_t vol_wet;
    uint16_t rate_wet;
    int16_t* adpcm_loop_state;
    int16_t adpcm_table[8][2][8];
    uint16_t filter_count;
    int16_t filter[8];
} g_rspa;

static uint64_t g_rw_cache_base[4];
static uint64_t g_rw_cache_end[4];
static uint32_t g_rw_cache_next = 0u;

static const int16_t g_resample_table[64][4] = {
    { 0x0c39, 0x66ad, 0x0d46, (int16_t)0xffdf }, { 0x0b39, 0x6696, 0x0e5f, (int16_t)0xffd8 },
    { 0x0a44, 0x6669, 0x0f83, (int16_t)0xffd0 }, { 0x095a, 0x6626, 0x10b4, (int16_t)0xffc8 },
    { 0x087d, 0x65cd, 0x11f0, (int16_t)0xffbf }, { 0x07ab, 0x655e, 0x1338, (int16_t)0xffb6 },
    { 0x06e4, 0x64d9, 0x148c, (int16_t)0xffac }, { 0x0628, 0x643f, 0x15eb, (int16_t)0xffa1 },
    { 0x0577, 0x638f, 0x1756, (int16_t)0xff96 }, { 0x04d1, 0x62cb, 0x18cb, (int16_t)0xff8a },
    { 0x0435, 0x61f3, 0x1a4c, (int16_t)0xff7e }, { 0x03a4, 0x6106, 0x1bd7, (int16_t)0xff71 },
    { 0x031c, 0x6007, 0x1d6c, (int16_t)0xff64 }, { 0x029f, 0x5ef5, 0x1f0b, (int16_t)0xff56 },
    { 0x022a, 0x5dd0, 0x20b3, (int16_t)0xff48 }, { 0x01be, 0x5c9a, 0x2264, (int16_t)0xff3a },
    { 0x015b, 0x5b53, 0x241e, (int16_t)0xff2c }, { 0x0101, 0x59fc, 0x25e0, (int16_t)0xff1e },
    { 0x00ae, 0x5896, 0x27a9, (int16_t)0xff10 }, { 0x0063, 0x5720, 0x297a, (int16_t)0xff02 },
    { 0x001f, 0x559d, 0x2b50, (int16_t)0xfef4 }, { (int16_t)0xffe2, 0x540d, 0x2d2c, (int16_t)0xfee8 },
    { (int16_t)0xffac, 0x5270, 0x2f0d, (int16_t)0xfedb }, { (int16_t)0xff7c, 0x50c7, 0x30f3, (int16_t)0xfed0 },
    { (int16_t)0xff53, 0x4f14, 0x32dc, (int16_t)0xfec6 }, { (int16_t)0xff2e, 0x4d57, 0x34c8, (int16_t)0xfebd },
    { (int16_t)0xff0f, 0x4b91, 0x36b6, (int16_t)0xfeb6 }, { (int16_t)0xfef5, 0x49c2, 0x38a5, (int16_t)0xfeb0 },
    { (int16_t)0xfedf, 0x47ed, 0x3a95, (int16_t)0xfeac }, { (int16_t)0xfece, 0x4611, 0x3c85, (int16_t)0xfeab },
    { (int16_t)0xfec0, 0x4430, 0x3e74, (int16_t)0xfeac }, { (int16_t)0xfeb6, 0x424a, 0x4060, (int16_t)0xfeaf },
    { (int16_t)0xfeaf, 0x4060, 0x424a, (int16_t)0xfeb6 }, { (int16_t)0xfeac, 0x3e74, 0x4430, (int16_t)0xfec0 },
    { (int16_t)0xfeab, 0x3c85, 0x4611, (int16_t)0xfece }, { (int16_t)0xfeac, 0x3a95, 0x47ed, (int16_t)0xfedf },
    { (int16_t)0xfeb0, 0x38a5, 0x49c2, (int16_t)0xfef5 }, { (int16_t)0xfeb6, 0x36b6, 0x4b91, (int16_t)0xff0f },
    { (int16_t)0xfebd, 0x34c8, 0x4d57, (int16_t)0xff2e }, { (int16_t)0xfec6, 0x32dc, 0x4f14, (int16_t)0xff53 },
    { (int16_t)0xfed0, 0x30f3, 0x50c7, (int16_t)0xff7c }, { (int16_t)0xfedb, 0x2f0d, 0x5270, (int16_t)0xffac },
    { (int16_t)0xfee8, 0x2d2c, 0x540d, (int16_t)0xffe2 }, { (int16_t)0xfef4, 0x2b50, 0x559d, 0x001f },
    { (int16_t)0xff02, 0x297a, 0x5720, 0x0063 }, { (int16_t)0xff10, 0x27a9, 0x5896, 0x00ae },
    { (int16_t)0xff1e, 0x25e0, 0x59fc, 0x0101 }, { (int16_t)0xff2c, 0x241e, 0x5b53, 0x015b },
    { (int16_t)0xff3a, 0x2264, 0x5c9a, 0x01be }, { (int16_t)0xff48, 0x20b3, 0x5dd0, 0x022a },
    { (int16_t)0xff56, 0x1f0b, 0x5ef5, 0x029f }, { (int16_t)0xff64, 0x1d6c, 0x6007, 0x031c },
    { (int16_t)0xff71, 0x1bd7, 0x6106, 0x03a4 }, { (int16_t)0xff7e, 0x1a4c, 0x61f3, 0x0435 },
    { (int16_t)0xff8a, 0x18cb, 0x62cb, 0x04d1 }, { (int16_t)0xff96, 0x1756, 0x638f, 0x0577 },
    { (int16_t)0xffa1, 0x15eb, 0x643f, 0x0628 }, { (int16_t)0xffac, 0x148c, 0x64d9, 0x06e4 },
    { (int16_t)0xffb6, 0x1338, 0x655e, 0x07ab }, { (int16_t)0xffbf, 0x11f0, 0x65cd, 0x087d },
    { (int16_t)0xffc8, 0x10b4, 0x6626, 0x095a }, { (int16_t)0xffd0, 0x0f83, 0x6669, 0x0a44 },
    { (int16_t)0xffd8, 0x0e5f, 0x6696, 0x0b39 }, { (int16_t)0xffdf, 0x0d46, 0x66ad, 0x0c39 }
};

/* ---- Audio subsystem & ring state ---- */

typedef struct rgds_audio_state_s {
    int initialized;
    int started;
    int suspended;
    rgds_runtime_ctx_t* ctx;
    rgds_audio_sink_t sink;
    uint32_t sample_rate;
    uint32_t primed_frames;
    uint32_t read_pos;
    uint32_t write_pos;
    uint32_t ring_queued;
    uint64_t submitted_frames;
    uint64_t rejected_frames;
    uint64_t underruns;
    uint64_t resyncs;
    uint64_t audio_tasks_run;
    int16_t ring[RGDS_AUDIO_MAX_QUEUED_FRAMES * RGDS_AUDIO_CHANNELS];
} rgds_audio_state_t;

static rgds_audio_state_t g_audio;

static void audio_set_error(rgds_status_t err, const char* detail) {
    if (g_audio.ctx != NULL) {
        rgds_runtime_set_error(g_audio.ctx, err, detail);
    }
}

static int validate_abi_version(uint32_t version) {
    uint32_t maj = RGDS_RUNTIME_ABI_VERSION_GET_MAJOR(version);
    uint32_t min = RGDS_RUNTIME_ABI_VERSION_GET_MINOR(version);
    return (maj == RGDS_RUNTIME_ABI_VERSION_MAJOR && min <= RGDS_RUNTIME_ABI_VERSION_MINOR);
}

static int validate_sink(const rgds_audio_sink_t* sink) {
    if (sink == NULL) {
        return 0;
    }
    if (sink->struct_size != sizeof(rgds_audio_sink_t) || !validate_abi_version(sink->abi_version)) {
        return 0;
    }
    if (sink->open == NULL || sink->close == NULL || sink->set_paused == NULL) {
        return 0;
    }
    return 1;
}

static inline int16_t clamp16(int32_t v) {
    if (v < -0x8000) {
        return -0x8000;
    }
    if (v > 0x7FFF) {
        return 0x7FFF;
    }
    return (int16_t)v;
}

static inline int32_t sign_extend_2bit(uint32_t v) {
    v &= 0x3u;
    return (v & 0x2u) ? (int32_t)(v | ~0x3u) : (int32_t)v;
}

static inline int32_t sign_extend_4bit(uint32_t v) {
    v &= 0xFu;
    return (v & 0x8u) ? (int32_t)(v | ~0xFu) : (int32_t)v;
}

/* ---- Checked RDRAM access for Acmd DMA commands ---- */

static int ext_range_ok(uint64_t addr, uint64_t len) {
    if (len == 0u) {
        return 1;
    }
    uint64_t end = addr + len;
    if (end < addr || addr < RGDS_LOW_ADDR_MIN || end > RGDS_LOW_ADDR_MAX) {
        return 0;
    }
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (addr >= g_rw_cache_base[i] && end <= g_rw_cache_end[i]) {
            return 1;
        }
    }

    FILE* f = fopen("/proc/self/maps", "r");
    if (f == NULL) {
        return 0;
    }
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f) != NULL) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = {0};
        if (sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) == 3) {
            if (perms[0] == 'r' && perms[1] == 'w' &&
                addr >= (uint64_t)lo && end <= (uint64_t)hi) {
                g_rw_cache_base[g_rw_cache_next] = (uint64_t)lo;
                g_rw_cache_end[g_rw_cache_next] = (uint64_t)hi;
                g_rw_cache_next = (g_rw_cache_next + 1u) & 3u;
                found = 1;
                break;
            }
        }
    }
    fclose(f);
    return found;
}

static void* ext_ptr(uint32_t raw_addr, uint32_t len) {
    uint32_t addr = raw_addr & 0x7FFFFFFFu;
    void* ptr = NULL;
    if (rgds_gbi_word_to_addr(addr, &ptr) != RGDS_OK) {
        return NULL;
    }
    if (!ext_range_ok((uint64_t)addr, (uint64_t)len)) {
        return NULL;
    }
    return ptr;
}

static int16_t* ext_state(uint32_t raw_addr) {
    static rgds_adpcm_state_t s_scratch;
    int16_t* p = (int16_t*)ext_ptr(raw_addr, sizeof(rgds_adpcm_state_t));
    if (p == NULL) {
        memset(s_scratch, 0, sizeof(s_scratch));
        return s_scratch;
    }
    return p;
}

/* ---- Acmd command implementations ---- */

static void acmd_clear_buffer(uint16_t addr, int32_t nbytes) {
    uint32_t len = RGDS_DMEM_LEN(RGDS_ROUND_UP_16(nbytes));
    memset(BUF_U8(addr), 0, len);
}

static void acmd_load_buffer(uint32_t src, uint16_t dest_addr, uint16_t nbytes) {
    uint32_t len = RGDS_DMEM_LEN(nbytes);
    const void* s = ext_ptr(src, len);
    if (s == NULL) {
        memset(BUF_U8(dest_addr), 0, len);
        return;
    }
    memcpy(BUF_U8(dest_addr), s, len);
}

static void acmd_save_buffer(uint16_t source_addr, uint32_t dst, uint16_t nbytes) {
    uint32_t len = RGDS_DMEM_LEN(RGDS_ROUND_DOWN_16(nbytes));
    void* d = ext_ptr(dst, len);
    if (d == NULL || len == 0u) {
        return;
    }
    memcpy(d, BUF_S16(source_addr), len);
}

static void acmd_load_adpcm(uint32_t nbytes, uint32_t src) {
    if (nbytes > sizeof(g_rspa.adpcm_table)) {
        nbytes = sizeof(g_rspa.adpcm_table);
    }
    const void* s = ext_ptr(src, nbytes);
    if (s == NULL) {
        return;
    }
    memcpy(g_rspa.adpcm_table, s, nbytes);
}

static void acmd_set_buffer(uint16_t in, uint16_t out, uint16_t nbytes) {
    g_rspa.in = in;
    g_rspa.out = out;
    g_rspa.nbytes = (uint16_t)RGDS_DMEM_LEN(nbytes);
}

static void acmd_interleave(uint16_t dest, uint16_t left, uint16_t right, uint16_t c) {
    int32_t count = RGDS_ROUND_UP_8((int32_t)c) / (int32_t)sizeof(int16_t) / 4;
    int16_t* l = BUF_S16(left);
    int16_t* r = BUF_S16(right);
    int16_t* d = BUF_S16(dest);
    while (count > 0) {
        int16_t l0 = *l++, l1 = *l++, l2 = *l++, l3 = *l++;
        int16_t r0 = *r++, r1 = *r++, r2 = *r++, r3 = *r++;
        *d++ = l0; *d++ = r0;
        *d++ = l1; *d++ = r1;
        *d++ = l2; *d++ = r2;
        *d++ = l3; *d++ = r3;
        --count;
    }
}

static void acmd_dmem_move(uint16_t in_addr, uint16_t out_addr, int32_t nbytes) {
    uint32_t len = RGDS_DMEM_LEN(RGDS_ROUND_UP_16(nbytes));
    memmove(BUF_U8(out_addr), BUF_U8(in_addr), len);
}

static void acmd_set_loop(uint32_t addr) {
    g_rspa.adpcm_loop_state = (int16_t*)ext_ptr(addr, sizeof(rgds_adpcm_state_t));
}

static void acmd_adpcm_dec(uint8_t flags, int16_t* state) {
    uint8_t* in = BUF_U8(g_rspa.in);
    int16_t* out = BUF_S16(g_rspa.out);
    int32_t nbytes = RGDS_ROUND_UP_32((int32_t)g_rspa.nbytes);

    if (flags & RGDS_A_INIT) {
        memset(out, 0, 16u * sizeof(int16_t));
    } else if (flags & RGDS_A_LOOP) {
        if (g_rspa.adpcm_loop_state != NULL) {
            memcpy(out, g_rspa.adpcm_loop_state, 16u * sizeof(int16_t));
        } else {
            memset(out, 0, 16u * sizeof(int16_t));
        }
    } else {
        memcpy(out, state, 16u * sizeof(int16_t));
    }
    out += 16;

    while (nbytes > 0) {
        uint8_t hdr = *in++;
        int32_t shift = (int32_t)(hdr >> 4);
        int32_t table_index = (int32_t)(hdr & 0x7u);
        int16_t(*tbl)[8] = g_rspa.adpcm_table[table_index];

        for (int i = 0; i < 2; ++i) {
            int16_t ins[8];
            int16_t prev1 = out[-1];
            int16_t prev2 = out[-2];
            if (flags & 4u) {
                for (int j = 0; j < 2; ++j) {
                    uint8_t b = *in++;
                    ins[j * 4 + 0] = (int16_t)(sign_extend_2bit(b >> 6) * (1 << shift));
                    ins[j * 4 + 1] = (int16_t)(sign_extend_2bit(b >> 4) * (1 << shift));
                    ins[j * 4 + 2] = (int16_t)(sign_extend_2bit(b >> 2) * (1 << shift));
                    ins[j * 4 + 3] = (int16_t)(sign_extend_2bit(b) * (1 << shift));
                }
            } else {
                for (int j = 0; j < 4; ++j) {
                    uint8_t b = *in++;
                    ins[j * 2 + 0] = (int16_t)(sign_extend_4bit(b >> 4) * (1 << shift));
                    ins[j * 2 + 1] = (int16_t)(sign_extend_4bit(b) * (1 << shift));
                }
            }
            for (int j = 0; j < 8; ++j) {
                int32_t acc = (int32_t)tbl[0][j] * (int32_t)prev2 +
                              (int32_t)tbl[1][j] * (int32_t)prev1 +
                              (int32_t)ins[j] * 2048;
                for (int k = 0; k < j; ++k) {
                    acc += (int32_t)tbl[1][(j - k) - 1] * (int32_t)ins[k];
                }
                *out++ = clamp16(acc >> 11);
            }
        }
        nbytes -= 16 * (int32_t)sizeof(int16_t);
    }
    memcpy(state, out - 16, 16u * sizeof(int16_t));
}

static void acmd_resample(uint8_t flags, uint16_t pitch, int16_t* state) {
    int16_t tmp[16];
    int16_t* in_initial = BUF_S16(g_rspa.in);
    int16_t* in = in_initial;
    int16_t* out = BUF_S16(g_rspa.out);
    int32_t nbytes = RGDS_ROUND_UP_16((int32_t)g_rspa.nbytes);
    uint32_t pitch_accumulator;

    if (flags & RGDS_A_INIT) {
        memset(tmp, 0, sizeof(tmp));
    } else {
        memcpy(tmp, state, 16u * sizeof(int16_t));
    }
    if (flags & 2u) {
        memcpy(in - 8, tmp + 8, 8u * sizeof(int16_t));
        in -= tmp[5] / (int32_t)sizeof(int16_t);
    }
    in -= 4;
    pitch_accumulator = (uint16_t)tmp[4];
    memcpy(in, tmp, 4u * sizeof(int16_t));

    do {
        for (int i = 0; i < 8; ++i) {
            const int16_t* tbl = g_resample_table[(pitch_accumulator * 64u) >> 16];
            int32_t sample = ((in[0] * tbl[0] + 0x4000) >> 15) +
                             ((in[1] * tbl[1] + 0x4000) >> 15) +
                             ((in[2] * tbl[2] + 0x4000) >> 15) +
                             ((in[3] * tbl[3] + 0x4000) >> 15);
            *out++ = clamp16(sample);

            pitch_accumulator += ((uint32_t)pitch << 1);
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000u;
        }
        nbytes -= 8 * (int32_t)sizeof(int16_t);
    } while (nbytes > 0);

    state[4] = (int16_t)(uint16_t)pitch_accumulator;
    memcpy(state, in, 4u * sizeof(int16_t));
    int32_t rem = (int32_t)((in - in_initial + 4) & 7);
    in -= rem;
    if (rem != 0) {
        rem = -8 - rem;
    }
    state[5] = (int16_t)rem;
    memcpy(state + 8, in, 8u * sizeof(int16_t));
}

static void acmd_env_setup1(uint8_t initial_vol_wet, uint16_t rate_wet,
                            uint16_t rate_left, uint16_t rate_right) {
    g_rspa.vol_wet = (uint16_t)((uint16_t)initial_vol_wet << 8);
    g_rspa.rate_wet = rate_wet;
    g_rspa.rate[0] = rate_left;
    g_rspa.rate[1] = rate_right;
}

static void acmd_env_setup2(uint16_t initial_vol_left, uint16_t initial_vol_right) {
    g_rspa.vol[0] = initial_vol_left;
    g_rspa.vol[1] = initial_vol_right;
}

static void acmd_env_mixer(uint16_t in_addr, uint16_t n_samples, int swap_reverb,
                           int neg_3, int neg_2, int neg_left, int neg_right,
                           uint32_t wet_dry_addr) {
    int16_t* in = BUF_S16(in_addr);
    int16_t* dry[2] = {
        BUF_S16(((wet_dry_addr >> 24) & 0xFFu) << 4),
        BUF_S16(((wet_dry_addr >> 16) & 0xFFu) << 4)
    };
    int16_t* wet[2] = {
        BUF_S16(((wet_dry_addr >> 8) & 0xFFu) << 4),
        BUF_S16((wet_dry_addr & 0xFFu) << 4)
    };
    int16_t negs[4] = {
        neg_left ? -1 : 0,
        neg_right ? -1 : 0,
        neg_3 ? -4 : 0,
        neg_2 ? -2 : 0
    };
    int swapped[2] = { swap_reverb ? 1 : 0, swap_reverb ? 0 : 1 };
    int32_t n = RGDS_ROUND_UP_16((int32_t)n_samples);
    uint16_t vols[2] = { g_rspa.vol[0], g_rspa.vol[1] };
    uint16_t rates[2] = { g_rspa.rate[0], g_rspa.rate[1] };
    uint16_t vol_wet = g_rspa.vol_wet;
    uint16_t rate_wet = g_rspa.rate_wet;

    do {
        for (int i = 0; i < 8; ++i) {
            int16_t samples[2] = { *in, *in };
            in++;
            for (int j = 0; j < 2; ++j) {
                samples[j] = (int16_t)(((samples[j] * (int32_t)vols[j]) >> 16) ^ negs[j]);
            }
            for (int j = 0; j < 2; ++j) {
                *dry[j] = clamp16(*dry[j] + samples[j]);
                dry[j]++;
                int16_t w = (int16_t)(((samples[swapped[j]] * (int32_t)vol_wet) >> 16) ^ negs[2 + j]);
                *wet[j] = clamp16(*wet[j] + w);
                wet[j]++;
            }
        }
        vols[0] += rates[0];
        vols[1] += rates[1];
        vol_wet += rate_wet;
        n -= 8;
    } while (n > 0);
}

static void acmd_mix(uint16_t count, int16_t gain, uint16_t in_addr, uint16_t out_addr) {
    int32_t nbytes = RGDS_ROUND_UP_32(RGDS_ROUND_DOWN_16((int32_t)(count << 4)));
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);

    if (gain == -0x8000) {
        while (nbytes > 0) {
            for (int i = 0; i < 16; ++i) {
                int32_t sample = (int32_t)*out - (int32_t)*in++;
                *out++ = clamp16(sample);
            }
            nbytes -= 16 * (int32_t)sizeof(int16_t);
        }
        return;
    }

    while (nbytes > 0) {
        for (int i = 0; i < 16; ++i) {
            int32_t sample = (((int32_t)*out * 0x7FFF + (int32_t)*in++ * (int32_t)gain) + 0x4000) >> 15;
            *out++ = clamp16(sample);
        }
        nbytes -= 16 * (int32_t)sizeof(int16_t);
    }
}

static void acmd_s8_dec(uint8_t flags, int16_t* state) {
    uint8_t* in = BUF_U8(g_rspa.in);
    int16_t* out = BUF_S16(g_rspa.out);
    int32_t nbytes = RGDS_ROUND_UP_32((int32_t)g_rspa.nbytes);

    if (flags & RGDS_A_INIT) {
        memset(out, 0, 16u * sizeof(int16_t));
    } else if (flags & RGDS_A_LOOP) {
        if (g_rspa.adpcm_loop_state != NULL) {
            memcpy(out, g_rspa.adpcm_loop_state, 16u * sizeof(int16_t));
        } else {
            memset(out, 0, 16u * sizeof(int16_t));
        }
    } else {
        memcpy(out, state, 16u * sizeof(int16_t));
    }
    out += 16;

    while (nbytes > 0) {
        for (int i = 0; i < 16; ++i) {
            *out++ = (int16_t)((int32_t)(int8_t)(*in++) * 256);
        }
        nbytes -= 16 * (int32_t)sizeof(int16_t);
    }
    memcpy(state, out - 16, 16u * sizeof(int16_t));
}

static void acmd_add_mixer(uint16_t count, uint16_t in_addr, uint16_t out_addr) {
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int32_t nbytes = RGDS_ROUND_UP_64(RGDS_ROUND_DOWN_16((int32_t)count));

    do {
        for (int i = 0; i < 16; ++i) {
            *out = clamp16((int32_t)*out + (int32_t)*in++);
            out++;
        }
        nbytes -= 16 * (int32_t)sizeof(int16_t);
    } while (nbytes > 0);
}

static void acmd_duplicate(uint16_t count, uint16_t in_addr, uint16_t out_addr) {
    uint8_t* in = BUF_U8(in_addr);
    uint8_t* out = BUF_U8(out_addr);
    uint8_t tmp[128];
    memcpy(tmp, in, 128u);
    do {
        memcpy(out, tmp, 128u);
        out += 128;
    } while (count-- > 0 && out < g_dmem.as_u8 + sizeof(g_dmem) - 128u);
}

static void acmd_resample_zoh(uint16_t pitch, uint16_t start_fract) {
    int16_t* in = BUF_S16(g_rspa.in);
    int16_t* out = BUF_S16(g_rspa.out);
    int32_t nbytes = RGDS_ROUND_UP_8((int32_t)g_rspa.nbytes);
    uint32_t pos = start_fract;
    uint32_t pitch_add = (uint32_t)pitch << 2;

    do {
        for (int i = 0; i < 4; ++i) {
            *out++ = in[pos >> 17];
            pos += pitch_add;
        }
        nbytes -= 4 * (int32_t)sizeof(int16_t);
    } while (nbytes > 0);
}

static void acmd_interl(uint16_t in_addr, uint16_t out_addr, uint16_t n_samples) {
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int32_t n = (int32_t)RGDS_DMEM_LEN(RGDS_ROUND_UP_8((int32_t)n_samples) * 2) / 2;

    do {
        for (int i = 0; i < 8; ++i) {
            *out++ = *in++;
            in++;
        }
        n -= 8;
    } while (n > 0);
}

static void acmd_filter(uint8_t flags, uint16_t count_or_buf, uint32_t addr) {
    int16_t* state_or_filter = ext_state(addr);
    if (flags > RGDS_A_INIT) {
        g_rspa.filter_count = (uint16_t)RGDS_DMEM_LEN(RGDS_ROUND_UP_16((int32_t)count_or_buf));
        memcpy(g_rspa.filter, state_or_filter, sizeof(g_rspa.filter));
        return;
    }

    int16_t tmp[16], tmp2[8];
    int32_t count = (int32_t)g_rspa.filter_count;
    int16_t* buf = BUF_S16(count_or_buf);

    if (flags == RGDS_A_INIT) {
        memset(tmp, 0, sizeof(tmp));
        memset(tmp2, 0, sizeof(tmp2));
    } else {
        memcpy(tmp, state_or_filter, 8u * sizeof(int16_t));
        memcpy(tmp2, state_or_filter + 8, 8u * sizeof(int16_t));
    }

    for (int i = 0; i < 8; ++i) {
        g_rspa.filter[i] = (int16_t)((tmp2[i] + g_rspa.filter[i]) / 2);
    }

    do {
        memcpy(tmp + 8, buf, 8u * sizeof(int16_t));
        for (int i = 0; i < 8; ++i) {
            int64_t sample = 0x4000;
            for (int j = 0; j < 8; ++j) {
                sample += (int64_t)tmp[i + j] * (int64_t)g_rspa.filter[7 - j];
            }
            buf[i] = clamp16((int32_t)(sample >> 15));
        }
        memcpy(tmp, tmp + 8, 8u * sizeof(int16_t));
        buf += 8;
        count -= 8 * (int32_t)sizeof(int16_t);
    } while (count > 0);

    memcpy(state_or_filter, tmp, 8u * sizeof(int16_t));
    memcpy(state_or_filter + 8, g_rspa.filter, 8u * sizeof(int16_t));
}

static void acmd_hilo_gain(uint8_t g, uint16_t count, uint16_t addr) {
    int16_t* samples = BUF_S16(addr);
    int32_t nbytes = (int32_t)RGDS_DMEM_LEN(RGDS_ROUND_UP_32((int32_t)count));

    do {
        for (int i = 0; i < 8; ++i) {
            *samples = clamp16((*samples * (int32_t)g) >> 4);
            samples++;
        }
        nbytes -= 8;
    } while (nbytes > 0);
}

static void acmd_unk19(uint8_t f, uint16_t count, uint16_t out_addr, uint16_t in_addr) {
    int32_t nbytes = (int32_t)RGDS_DMEM_LEN(RGDS_ROUND_UP_64((int32_t)count));
    int16_t* in = BUF_S16((uint16_t)(in_addr + f));
    int16_t* out = BUF_S16(out_addr);
    int16_t tbl[32];

    memcpy(tbl, in, 32u * sizeof(int16_t));
    do {
        for (int i = 0; i < 32; ++i) {
            out[i] = clamp16((int32_t)out[i] * (int32_t)tbl[i]);
        }
        out += 32;
        nbytes -= 32 * (int32_t)sizeof(int16_t);
    } while (nbytes > 0);
}

/* ---- Ring buffer & sink helpers ---- */

static int query_total_queued(uint32_t* out_total) {
    uint32_t sink_q = 0u;
    if (g_audio.sink.queued_frames != NULL) {
        if (g_audio.sink.queued_frames(g_audio.sink.user_ctx, &sink_q) < 0) {
            audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink queued_frames failed");
            return -1;
        }
    }
    if (sink_q > UINT32_MAX - g_audio.ring_queued) {
        audio_set_error(RGDS_ERR_RESOURCE_LIMIT, "audio queued frames overflow");
        return -1;
    }
    *out_total = g_audio.ring_queued + sink_q;
    return 0;
}

static void ring_push(const int16_t* pcm, uint32_t frames) {
    uint32_t cap = RGDS_AUDIO_MAX_QUEUED_FRAMES;
    uint32_t first = cap - g_audio.write_pos;
    if (first > frames) {
        first = frames;
    }
    memcpy(&g_audio.ring[g_audio.write_pos * RGDS_AUDIO_CHANNELS],
           pcm,
           (size_t)first * RGDS_AUDIO_FRAME_BYTES);
    uint32_t rem = frames - first;
    if (rem > 0u) {
        memcpy(&g_audio.ring[0],
               pcm + (size_t)first * RGDS_AUDIO_CHANNELS,
               (size_t)rem * RGDS_AUDIO_FRAME_BYTES);
    }
    g_audio.write_pos = (g_audio.write_pos + frames) % cap;
    g_audio.ring_queued += frames;
}

static int drain_ring_to_sink(void) {
    if (g_audio.sink.write_pcm == NULL || !g_audio.started || g_audio.suspended) {
        return 0;
    }
    while (g_audio.ring_queued > 0u) {
        uint32_t cap = RGDS_AUDIO_MAX_QUEUED_FRAMES;
        uint32_t contig = cap - g_audio.read_pos;
        if (contig > g_audio.ring_queued) {
            contig = g_audio.ring_queued;
        }
        int32_t written = g_audio.sink.write_pcm(
            g_audio.sink.user_ctx,
            &g_audio.ring[g_audio.read_pos * RGDS_AUDIO_CHANNELS],
            contig);
        if (written < 0 || (uint32_t)written > contig) {
            audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink write_pcm failed");
            return -1;
        }
        if (written == 0) {
            break;
        }
        g_audio.read_pos = (g_audio.read_pos + (uint32_t)written) % cap;
        g_audio.ring_queued -= (uint32_t)written;
    }
    return 0;
}

static int clear_ring_and_sink(void) {
    g_audio.read_pos = 0u;
    g_audio.write_pos = 0u;
    g_audio.ring_queued = 0u;
    g_audio.started = 0;
    g_audio.primed_frames = 0u;
    if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 1) < 0) {
        audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink pause failed");
        return -1;
    }
    if (g_audio.sink.clear != NULL && g_audio.sink.clear(g_audio.sink.user_ctx) < 0) {
        audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink clear failed");
        return -1;
    }
    return 0;
}

/* ---- Hook binding helpers ---- */

static void audio_bind_hooks(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    rgds_port_hooks_t hooks = {0};
    if (rgds_runtime_get_hooks(ctx, &hooks) != RGDS_OK) {
        memset(&hooks, 0, sizeof(hooks));
        hooks.abi_version = RGDS_RUNTIME_ABI_VERSION;
        hooks.struct_size = sizeof(rgds_port_hooks_t);
    }
    hooks.run_audio_task = rgds_audio_run_task;
    hooks.audio_set_rate = rgds_audio_set_rate;
    hooks.audio_queued_frames = rgds_audio_queued_frames;
    hooks.audio_submit = rgds_audio_submit;
    (void)rgds_runtime_bind_hooks(ctx, &hooks);
}

static void audio_unbind_hooks(rgds_runtime_ctx_t* ctx) {
    if (ctx == NULL) {
        return;
    }
    rgds_port_hooks_t hooks = {0};
    if (rgds_runtime_get_hooks(ctx, &hooks) == RGDS_OK) {
        hooks.run_audio_task = NULL;
        hooks.audio_set_rate = NULL;
        hooks.audio_queued_frames = NULL;
        hooks.audio_submit = NULL;
        (void)rgds_runtime_bind_hooks(ctx, &hooks);
    }
}

/* ---- Public lifecycle & hook implementations ---- */

rgds_status_t rgds_audio_init(rgds_runtime_ctx_t* ctx, const rgds_audio_sink_t* sink) {
    if (g_audio.initialized) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_ALREADY_INIT, "audio already initialized");
        }
        return RGDS_ERR_ALREADY_INIT;
    }
    if (!validate_sink(sink)) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_INVALID_ARG, "invalid or NULL audio sink");
        }
        return RGDS_ERR_INVALID_ARG;
    }

    memset(&g_audio, 0, sizeof(g_audio));
    memset(&g_dmem, 0, sizeof(g_dmem));
    memset(&g_rspa, 0, sizeof(g_rspa));
    memset(g_rw_cache_base, 0, sizeof(g_rw_cache_base));
    memset(g_rw_cache_end, 0, sizeof(g_rw_cache_end));
    g_rw_cache_next = 0u;

    gPortPerfAudioUnderruns = 0u;
    gPortPerfAudioDrops = 0u;
    gPortAudioResync = 0;

    g_audio.ctx = ctx;
    g_audio.sink = *sink;
    g_audio.sample_rate = RGDS_AUDIO_DEFAULT_RATE;

    if (g_audio.sink.open(g_audio.sink.user_ctx, g_audio.sample_rate,
                          (uint16_t)RGDS_AUDIO_CHANNELS, 512u) < 0) {
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_SUBSYSTEM_FAIL, "audio sink open failed");
        }
        memset(&g_audio, 0, sizeof(g_audio));
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 1) < 0) {
        g_audio.sink.close(g_audio.sink.user_ctx);
        if (ctx != NULL) {
            rgds_runtime_set_error(ctx, RGDS_ERR_SUBSYSTEM_FAIL, "audio sink initial pause failed");
        }
        memset(&g_audio, 0, sizeof(g_audio));
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }

    g_audio.initialized = 1;
    audio_bind_hooks(ctx);
    return RGDS_OK;
}

void rgds_audio_shutdown(rgds_runtime_ctx_t* ctx) {
    if (!g_audio.initialized) {
        return;
    }
    rgds_runtime_ctx_t* target_ctx = (ctx != NULL) ? ctx : g_audio.ctx;
    audio_unbind_hooks(target_ctx);
    if (g_audio.sink.close != NULL) {
        g_audio.sink.close(g_audio.sink.user_ctx);
    }
    memset(&g_audio, 0, sizeof(g_audio));
    memset(&g_dmem, 0, sizeof(g_dmem));
    memset(&g_rspa, 0, sizeof(g_rspa));
}

rgds_status_t rgds_audio_suspend(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    if (!g_audio.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (g_audio.suspended) {
        return RGDS_OK;
    }
    if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 1) < 0) {
        audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio suspend pause failed");
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    g_audio.suspended = 1;
    return RGDS_OK;
}

rgds_status_t rgds_audio_resume(rgds_runtime_ctx_t* ctx) {
    (void)ctx;
    if (!g_audio.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (!g_audio.suspended) {
        return RGDS_OK;
    }
    g_audio.suspended = 0;
    if (g_audio.started) {
        if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 0) < 0) {
            audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio resume unpause failed");
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
        if (drain_ring_to_sink() < 0) {
            return RGDS_ERR_SUBSYSTEM_FAIL;
        }
    }
    return RGDS_OK;
}

int rgds_audio_is_initialized(void) {
    return g_audio.initialized;
}

s32 rgds_audio_run_task(OSTask* t) {
    if (!g_audio.initialized) {
        audio_set_error(RGDS_ERR_BAD_STATE, "rgds_audio_run_task uninitialized");
        return -1;
    }
    if (t == NULL || t->t.type != M_AUDTASK || t->t.data_ptr == NULL) {
        audio_set_error(RGDS_ERR_INVALID_ARG, "rgds_audio_run_task invalid OSTask");
        return -1;
    }
    if (t->t.data_size == 0u || (t->t.data_size & 7u) != 0u ||
        t->t.data_size > RGDS_AUDIO_MAX_TASK_CMDS * 8u) {
        audio_set_error(RGDS_ERR_INVALID_ARG, "rgds_audio_run_task invalid data_size");
        return -1;
    }

    const uint8_t* cmd_bytes = (const uint8_t*)t->t.data_ptr;
    uint32_t count = t->t.data_size / 8u;

    for (uint32_t k = 0u; k < count; ++k) {
        uint32_t w0 = 0u, w1 = 0u;
        memcpy(&w0, cmd_bytes + (size_t)k * 8u, sizeof(w0));
        memcpy(&w1, cmd_bytes + (size_t)k * 8u + 4u, sizeof(w1));

        switch (w0 >> 24) {
            case RGDS_ACMD_SPNOOP:
            case RGDS_ACMD_UNK3:
                break;
            case RGDS_ACMD_ADPCM:
                acmd_adpcm_dec((uint8_t)((w0 >> 16) & 0xFFu), ext_state(w1));
                break;
            case RGDS_ACMD_CLEARBUFF:
                acmd_clear_buffer((uint16_t)(w0 & 0xFFFFu), (int32_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_ADDMIXER:
                acmd_add_mixer((uint16_t)(((w0 >> 16) & 0xFFu) << 4),
                               (uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_RESAMPLE:
                acmd_resample((uint8_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu),
                              ext_state(w1));
                break;
            case RGDS_ACMD_RESAMPLE_ZOH:
                acmd_resample_zoh((uint16_t)(w0 & 0xFFFFu), (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_FILTER:
                acmd_filter((uint8_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu), w1);
                break;
            case RGDS_ACMD_SETBUFF:
                acmd_set_buffer((uint16_t)(w0 & 0xFFFFu), (uint16_t)(w1 >> 16),
                                (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_DUPLICATE:
                acmd_duplicate((uint16_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu),
                               (uint16_t)(w1 >> 16));
                break;
            case RGDS_ACMD_DMEMMOVE:
                acmd_dmem_move((uint16_t)(w0 & 0xFFFFu), (uint16_t)(w1 >> 16),
                               (int32_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_LOADADPCM:
                acmd_load_adpcm(w0 & 0xFFFFFFu, w1);
                break;
            case RGDS_ACMD_MIXER:
                acmd_mix((uint16_t)((w0 >> 16) & 0xFFu), (int16_t)(w0 & 0xFFFFu),
                         (uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_INTERLEAVE:
                acmd_interleave((uint16_t)(w0 & 0xFFFFu), (uint16_t)(w1 >> 16),
                                (uint16_t)(w1 & 0xFFFFu), (uint16_t)(((w0 >> 16) & 0xFFu) << 4));
                break;
            case RGDS_ACMD_HILOGAIN:
                acmd_hilo_gain((uint8_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu),
                               (uint16_t)(w1 >> 16));
                break;
            case RGDS_ACMD_SETLOOP:
                acmd_set_loop(w1);
                break;
            case RGDS_ACMD_INTERL:
                acmd_interl((uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu),
                            (uint16_t)(w0 & 0xFFFFu));
                break;
            case RGDS_ACMD_ENVSETUP1:
                acmd_env_setup1((uint8_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu),
                                (uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_ENVMIXER:
                acmd_env_mixer((uint16_t)(((w0 >> 16) & 0xFFu) << 4),
                               (uint16_t)((w0 >> 8) & 0xFFu),
                               (int)((w0 >> 4) & 1u), (int)((w0 >> 3) & 1u),
                               (int)((w0 >> 2) & 1u), (int)((w0 >> 1) & 1u),
                               (int)(w0 & 1u), w1);
                break;
            case RGDS_ACMD_LOADBUFF:
                acmd_load_buffer(w1, (uint16_t)(w0 & 0xFFFFu),
                                 (uint16_t)(((w0 >> 16) & 0xFFu) << 4));
                break;
            case RGDS_ACMD_SAVEBUFF:
                acmd_save_buffer((uint16_t)(w0 & 0xFFFFu), w1,
                                 (uint16_t)(((w0 >> 16) & 0xFFu) << 4));
                break;
            case RGDS_ACMD_ENVSETUP2:
                acmd_env_setup2((uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu));
                break;
            case RGDS_ACMD_S8DEC:
                acmd_s8_dec((uint8_t)((w0 >> 16) & 0xFFu), ext_state(w1));
                break;
            case RGDS_ACMD_UNK19:
                acmd_unk19((uint8_t)((w0 >> 16) & 0xFFu), (uint16_t)(w0 & 0xFFFFu),
                           (uint16_t)(w1 >> 16), (uint16_t)(w1 & 0xFFFFu));
                break;
            default:
                break;
        }
    }

    g_audio.audio_tasks_run++;
    return 0;
}

s32 rgds_audio_set_rate(u32 rate) {
    if (!g_audio.initialized) {
        audio_set_error(RGDS_ERR_BAD_STATE, "rgds_audio_set_rate uninitialized");
        return -1;
    }
    if (rate == 0u || rate > (u32)INT32_MAX) {
        audio_set_error(RGDS_ERR_INVALID_ARG, "rgds_audio_set_rate invalid rate");
        return -1;
    }
    int actual = (int)rate;
    if (g_audio.sink.set_rate != NULL) {
        actual = g_audio.sink.set_rate(g_audio.sink.user_ctx, rate);
        if (actual <= 0) {
            audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink set_rate failed");
            return -1;
        }
    }
    g_audio.sample_rate = (uint32_t)actual;
    return (s32)actual;
}

s32 rgds_audio_queued_frames(u32* out_frames) {
    if (!g_audio.initialized) {
        audio_set_error(RGDS_ERR_BAD_STATE, "rgds_audio_queued_frames uninitialized");
        return -1;
    }
    if (out_frames == NULL) {
        audio_set_error(RGDS_ERR_INVALID_ARG, "rgds_audio_queued_frames null out_frames");
        return -1;
    }

    uint32_t total = 0u;
    if (query_total_queued(&total) < 0) {
        return -1;
    }
    uint32_t margin = (gPortAudioMargin > 0) ? (uint32_t)gPortAudioMargin : 0u;
    uint32_t effective = (total > margin) ? (total - margin) : 0u;
    if (effective > (UINT32_MAX / 4u)) {
        audio_set_error(RGDS_ERR_RESOURCE_LIMIT, "queued frames exceeds ABI bound");
        return -1;
    }
    *out_frames = effective;
    return 0;
}

s32 rgds_audio_submit(const s16* pcm, u32 frames) {
    if (!g_audio.initialized) {
        audio_set_error(RGDS_ERR_BAD_STATE, "rgds_audio_submit uninitialized");
        return -1;
    }
    if (pcm == NULL || frames == 0u || frames > RGDS_AUDIO_MAX_SUBMIT_FRAMES) {
        g_audio.rejected_frames += frames;
        gPortPerfAudioDrops++;
        audio_set_error(RGDS_ERR_INVALID_ARG, "rgds_audio_submit invalid buffer or frame count");
        return -1;
    }

    if (gPortAudioResync != 0) {
        if (clear_ring_and_sink() < 0) {
            return -1;
        }
        gPortAudioResync = 0;
        g_audio.resyncs++;
    }

    uint32_t total_queued = 0u;
    if (query_total_queued(&total_queued) < 0) {
        return -1;
    }

    if (g_audio.started && !g_audio.suspended && total_queued == 0u) {
        g_audio.underruns++;
        gPortPerfAudioUnderruns++;
        g_audio.started = 0;
        g_audio.primed_frames = 0u;
        if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 1) < 0) {
            audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink pause on underrun failed");
            return -1;
        }
    }

    if (frames > RGDS_AUDIO_MAX_QUEUED_FRAMES ||
        total_queued > RGDS_AUDIO_MAX_QUEUED_FRAMES - frames) {
        g_audio.rejected_frames += frames;
        gPortPerfAudioDrops++;
        audio_set_error(RGDS_ERR_RESOURCE_LIMIT, "audio ring overflow");
        return -1;
    }

    ring_push(pcm, frames);
    g_audio.submitted_frames += frames;

    if (!g_audio.started) {
        g_audio.primed_frames += frames;
        if (g_audio.primed_frames >= RGDS_AUDIO_START_FRAMES) {
            if (!g_audio.suspended) {
                if (g_audio.sink.set_paused(g_audio.sink.user_ctx, 0) < 0) {
                    audio_set_error(RGDS_ERR_SUBSYSTEM_FAIL, "audio sink unpause failed");
                    return -1;
                }
            }
            g_audio.started = 1;
        }
    }

    if (drain_ring_to_sink() < 0) {
        return -1;
    }

    return 0;
}

uint32_t rgds_audio_pull_pcm(int16_t* out_pcm, uint32_t max_frames) {
    if (!g_audio.initialized || g_audio.suspended || !g_audio.started ||
        out_pcm == NULL || max_frames == 0u || g_audio.ring_queued == 0u) {
        return 0u;
    }

    uint32_t count = max_frames;
    if (count > g_audio.ring_queued) {
        count = g_audio.ring_queued;
    }
    uint32_t cap = RGDS_AUDIO_MAX_QUEUED_FRAMES;
    uint32_t first = cap - g_audio.read_pos;
    if (first > count) {
        first = count;
    }
    memcpy(out_pcm,
           &g_audio.ring[g_audio.read_pos * RGDS_AUDIO_CHANNELS],
           (size_t)first * RGDS_AUDIO_FRAME_BYTES);
    uint32_t rem = count - first;
    if (rem > 0u) {
        memcpy(out_pcm + (size_t)first * RGDS_AUDIO_CHANNELS,
               &g_audio.ring[0],
               (size_t)rem * RGDS_AUDIO_FRAME_BYTES);
    }
    g_audio.read_pos = (g_audio.read_pos + count) % cap;
    g_audio.ring_queued -= count;
    return count;
}

rgds_status_t rgds_audio_resync(void) {
    if (!g_audio.initialized) {
        return RGDS_ERR_BAD_STATE;
    }
    if (clear_ring_and_sink() < 0) {
        return RGDS_ERR_SUBSYSTEM_FAIL;
    }
    gPortAudioResync = 0;
    g_audio.resyncs++;
    return RGDS_OK;
}

rgds_audio_stats_t rgds_audio_get_stats(void) {
    rgds_audio_stats_t out = {
        .submitted_frames = g_audio.submitted_frames,
        .rejected_frames = g_audio.rejected_frames,
        .underruns = g_audio.underruns,
        .resyncs = g_audio.resyncs,
        .audio_tasks_run = g_audio.audio_tasks_run,
        .queued_frames = g_audio.ring_queued,
        .primed_frames = g_audio.primed_frames,
        .sample_rate = g_audio.sample_rate,
        .started = g_audio.started,
        .suspended = g_audio.suspended
    };
    return out;
}

/* ---- RGDS_SUBSYS_AUDIO vtable & descriptor ---- */

static rgds_status_t vtable_run_audio_task(void* impl_ctx, void* ostask) {
    (void)impl_ctx;
    return (rgds_audio_run_task((OSTask*)ostask) == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static int32_t vtable_set_rate(void* impl_ctx, uint32_t rate) {
    (void)impl_ctx;
    return (int32_t)rgds_audio_set_rate(rate);
}

static rgds_status_t vtable_queued_frames(void* impl_ctx, uint32_t* out_frames) {
    (void)impl_ctx;
    return (rgds_audio_queued_frames(out_frames) == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static rgds_status_t vtable_submit_pcm(void* impl_ctx, const int16_t* pcm, uint32_t frames) {
    (void)impl_ctx;
    return (rgds_audio_submit(pcm, frames) == 0) ? RGDS_OK : RGDS_ERR_SUBSYSTEM_FAIL;
}

static const rgds_audio_vtable_t g_audio_vtable = {
    .abi_version = RGDS_RUNTIME_ABI_VERSION,
    .struct_size = sizeof(rgds_audio_vtable_t),
    .run_audio_task = vtable_run_audio_task,
    .set_rate = vtable_set_rate,
    .queued_frames = vtable_queued_frames,
    .submit_pcm = vtable_submit_pcm
};

static rgds_status_t audio_subsys_init(void* impl_ctx, void* runtime_ctx) {
    return rgds_audio_init((rgds_runtime_ctx_t*)runtime_ctx, (const rgds_audio_sink_t*)impl_ctx);
}

static void audio_subsys_shutdown(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    rgds_audio_shutdown((rgds_runtime_ctx_t*)runtime_ctx);
}

static rgds_status_t audio_subsys_suspend(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_audio_suspend((rgds_runtime_ctx_t*)runtime_ctx);
}

static rgds_status_t audio_subsys_resume(void* impl_ctx, void* runtime_ctx) {
    (void)impl_ctx;
    return rgds_audio_resume((rgds_runtime_ctx_t*)runtime_ctx);
}

rgds_status_t rgds_audio_subsystem_register(
    rgds_runtime_ctx_t* ctx,
    const rgds_audio_sink_t* sink) {
    if (ctx == NULL) {
        return RGDS_ERR_INVALID_ARG;
    }
    rgds_subsystem_desc_t desc = {
        .id = RGDS_SUBSYS_AUDIO,
        .name = "audio",
        .abi_version = RGDS_RUNTIME_ABI_VERSION,
        .struct_size = sizeof(rgds_subsystem_desc_t),
        .dep_count = 1u,
        .deps = { RGDS_SUBSYS_CORE },
        .init = audio_subsys_init,
        .shutdown = audio_subsys_shutdown,
        .suspend = audio_subsys_suspend,
        .resume = audio_subsys_resume,
        .impl_ctx = (void*)sink,
        .vtable = &g_audio_vtable
    };
    return rgds_runtime_register_subsystem(ctx, &desc);
}
