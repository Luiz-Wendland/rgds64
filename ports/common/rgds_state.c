#define _POSIX_C_SOURCE 200809L
#include "rgds_state.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Never serialize C structs. All header integers are little endian. */
enum {
    H_VERSION = 8, H_SIZE = 12, H_ABI = 16, H_SCHEMA = 20,
    H_GAME = 24, H_ROM = 40, H_BUILD = 60, H_LENGTH = 92,
    H_DATA_CRC = 96, H_HEADER_CRC = 100, HEADER_SIZE = 104
};
static const unsigned char magic[8] = { 'R','G','D','S','S','T','A','T' };

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(unsigned char *p, uint32_t n)
{
    for (unsigned i = 0; i != 4; ++i)
        p[i] = (unsigned char)(n >> (8u * i));
}

/* IEEE CRC-32 catches accidental corruption only. The game must separately
 * validate all semantic data, including data from untrusted local files. */
static uint32_t crc32(const void *data, size_t n)
{
    const unsigned char *p = data;
    uint32_t crc = UINT32_MAX;
    for (; n; --n) {
        crc ^= *p++;
        for (unsigned i = 0; i != 8; ++i)
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & (0u - (crc & 1u)));
    }
    return ~crc;
}

static int nonzero(const unsigned char *p, size_t n)
{
    for (; n; --n)
        if (*p++)
            return 1;
    return 0;
}

int rgds_state_supported(const RgdsStatePort *p)
{
    if (!p || !p->backend.capture || !p->backend.prepare ||
            !p->backend.commit || !p->backend.discard)
        return 0;
    return p->directory_fd >= 0 && p->payload_limit != 0 &&
           p->payload_limit <= RGDS_STATE_MAX_PAYLOAD &&
           p->identity.abi == RGDS_STATE_ABI_AARCH64_LE_LP64 &&
           p->identity.schema != 0 &&
           nonzero(p->identity.game, sizeof p->identity.game) &&
           nonzero(p->identity.rom_sha1, sizeof p->identity.rom_sha1) &&
           nonzero(p->identity.build_sha256, sizeof p->identity.build_sha256);
}

/* 1 complete; 0 unexpected EOF; -1 actual read error. */
static int read_all(int fd, void *p, size_t n)
{
    unsigned char *out = p;
    while (n) {
        const ssize_t got = read(fd, out, n);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (!got)
            return 0;
        out += (size_t)got;
        n -= (size_t)got;
    }
    return 1;
}

static int write_all(int fd, const void *p, size_t n)
{
    const unsigned char *in = p;
    while (n) {
        const ssize_t got = write(fd, in, n);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return 0;
        in += (size_t)got;
        n -= (size_t)got;
    }
    return 1;
}

static int sync_fd(int fd)
{
    int rc;
    do { rc = fsync(fd); } while (rc < 0 && errno == EINTR);
    return rc == 0;
}

static void make_header(unsigned char h[HEADER_SIZE], const RgdsStateIdentity *id,
                        const void *payload, size_t length)
{
    memcpy(h, magic, sizeof magic);
    put32(h + H_VERSION, 1);
    put32(h + H_SIZE, HEADER_SIZE);
    put32(h + H_ABI, id->abi);
    put32(h + H_SCHEMA, id->schema);
    memcpy(h + H_GAME, id->game, sizeof id->game);
    memcpy(h + H_ROM, id->rom_sha1, sizeof id->rom_sha1);
    memcpy(h + H_BUILD, id->build_sha256, sizeof id->build_sha256);
    put32(h + H_LENGTH, (uint32_t)length);
    put32(h + H_DATA_CRC, crc32(payload, length));
    put32(h + H_HEADER_CRC, crc32(h, H_HEADER_CRC));
}

static RgdsStateResult check_header(const unsigned char h[HEADER_SIZE],
                                    const RgdsStateIdentity *id)
{
    if (memcmp(h, magic, sizeof magic) ||
            le32(h + H_HEADER_CRC) != crc32(h, H_HEADER_CRC))
        return RGDS_STATE_CORRUPT;
    if (le32(h + H_VERSION) != 1 || le32(h + H_SIZE) != HEADER_SIZE ||
            le32(h + H_ABI) != id->abi || le32(h + H_SCHEMA) != id->schema ||
            memcmp(h + H_GAME, id->game, sizeof id->game) ||
            memcmp(h + H_ROM, id->rom_sha1, sizeof id->rom_sha1) ||
            memcmp(h + H_BUILD, id->build_sha256, sizeof id->build_sha256))
        return RGDS_STATE_MISMATCH;
    return RGDS_STATE_OK;
}

static RgdsStateResult write_slot(const RgdsStatePort *p, const char *name)
{
    unsigned char h[HEADER_SIZE];
    RgdsStateResult result = RGDS_STATE_IO;
    size_t length = 0;
    void *payload = malloc(p->payload_limit);
    if (!payload)
        return result;
    if (!p->backend.capture(p->context, payload, p->payload_limit, &length)) {
        result = RGDS_STATE_BACKEND;
        goto done;
    }
    if (!length || length > p->payload_limit) {
        result = RGDS_STATE_LIMIT;
        goto done;
    }
    make_header(h, &p->identity, payload, length);
    char tmp[96];
    int fd = -1;
    /* The temporary file MUST reside on the same filesystem and be created
     * exclusively. Leftovers from a power cut are intentionally ignored.
     * Never follow/reuse a temp symlink or replace a slot with short data. */
    for (unsigned seq = 0; seq < 32; ++seq) {
        snprintf(tmp, sizeof tmp, ".%s.tmp.%ld.%u", name, (long)getpid(), seq);
        fd = openat(p->directory_fd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0 || errno != EEXIST)
            break;
    }
    if (fd >= 0) {
        const int complete = write_all(fd, h, sizeof h) &&
                             write_all(fd, payload, length) && sync_fd(fd);
        const int closed = close(fd) == 0;
        if (complete && closed && renameat(p->directory_fd, tmp, p->directory_fd, name) == 0)
            result = sync_fd(p->directory_fd) ? RGDS_STATE_OK : RGDS_STATE_DURABILITY_UNCONFIRMED;
        else
            (void)unlinkat(p->directory_fd, tmp, 0);
    }
done:
    free(payload);
    return result;
}

static RgdsStateResult read_slot(const RgdsStatePort *p, const char *name)
{
    RgdsStateResult result = RGDS_STATE_IO;
    unsigned char h[HEADER_SIZE], extra;
    void *payload = NULL;
    struct stat st;
    /* Nonblocking prevents a stale FIFO/device-like node from hanging the
     * game; only allow a regular, non-symlink slot file. */
    const int fd = openat(p->directory_fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return errno == ENOENT ? RGDS_STATE_EMPTY : RGDS_STATE_IO;
    if (fstat(fd, &st) < 0)
        goto done;
    if (!S_ISREG(st.st_mode) || st.st_size < HEADER_SIZE) {
        result = RGDS_STATE_CORRUPT;
        goto done;
    }
    if ((uintmax_t)st.st_size > (uintmax_t)HEADER_SIZE + p->payload_limit) {
        result = RGDS_STATE_LIMIT;
        goto done;
    }
    int got = read_all(fd, h, sizeof h);
    if (got != 1) {
        result = got < 0 ? RGDS_STATE_IO : RGDS_STATE_CORRUPT;
        goto done;
    }
    result = check_header(h, &p->identity);
    if (result != RGDS_STATE_OK)
        goto done;
    const size_t length = le32(h + H_LENGTH);
    if (!length || length > p->payload_limit) {
        result = RGDS_STATE_LIMIT;
        goto done;
    }
    if ((uintmax_t)st.st_size != (uintmax_t)HEADER_SIZE + length) {
        result = RGDS_STATE_CORRUPT;
        goto done;
    }
    result = RGDS_STATE_IO;
    payload = malloc(length);
    if (!payload)
        goto done;
    got = read_all(fd, payload, length);
    if (got != 1) {
        result = got < 0 ? RGDS_STATE_IO : RGDS_STATE_CORRUPT;
        goto done;
    }
    got = read_all(fd, &extra, 1);
    if (got != 0 || crc32(payload, length) != le32(h + H_DATA_CRC)) {
        result = got < 0 ? RGDS_STATE_IO : RGDS_STATE_CORRUPT;
        goto done;
    }
    void *plan = NULL;
    if (!p->backend.prepare(p->context, payload, length, &plan)) {
        result = RGDS_STATE_BACKEND;
        goto done;
    }
    p->backend.commit(p->context, plan);
    p->backend.discard(p->context, plan);
    result = RGDS_STATE_OK;
done:
    (void)close(fd);
    free(payload);
    return result;
}

static int valid_operation(RgdsStateOp op, unsigned slot)
{
    return (op == RGDS_STATE_SAVE || op == RGDS_STATE_LOAD) && slot <= RGDS_STATE_MANUAL_SLOTS;
}

RgdsStateResult rgds_state_request(const RgdsStatePort *p, RgdsStateRequest *r,
                                  RgdsStateOp op, unsigned slot)
{
    if (!r || !valid_operation(op, slot))
        return RGDS_STATE_INVALID;
    if (!rgds_state_supported(p))
        return RGDS_STATE_UNSUPPORTED;
    if (r->op)
        return RGDS_STATE_BUSY;
    r->op = op;
    r->slot = slot;
    return RGDS_STATE_OK;
}

RgdsStateResult rgds_state_service(const RgdsStatePort *p, RgdsStateRequest *r,
                                  int quiescent)
{
    if (!r)
        return RGDS_STATE_INVALID;
    if (!r->op)
        return RGDS_STATE_IDLE;
    if (!quiescent)
        return RGDS_STATE_BUSY;
    const RgdsStateRequest job = *r;
    r->op = 0;
    if (!valid_operation(job.op, job.slot))
        return RGDS_STATE_INVALID;
    if (!rgds_state_supported(p))
        return RGDS_STATE_UNSUPPORTED;
    char name[40];
    snprintf(name, sizeof name, "state-%u.rgstate", job.slot);
    return job.op == RGDS_STATE_SAVE ? write_slot(p, name) : read_slot(p, name);
}
