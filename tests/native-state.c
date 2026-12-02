#define _POSIX_C_SOURCE 200809L
#include "rgds_state.h"

#include <assert.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

enum { HEADER_BYTES = 104 };
static const char *const slot_one = "state-1.rgstate";

typedef struct {
    unsigned char value;
    int captured, prepared, committed, discarded, reject_capture, reject_load, overlong;
} Fixture;

static int capture(void *ctx, void *p, size_t cap, size_t *len)
{
    Fixture *f = ctx;
    ++f->captured;
    assert(cap >= 2);
    unsigned char *payload = p;
    payload[0] = f->value;
    payload[1] = 0xa1;
    *len = f->overlong ? cap + 1 : 2;
    return !f->reject_capture;
}

static int prepare(void *ctx, const void *p, size_t len, void **plan)
{
    Fixture *f = ctx;
    const unsigned char *payload = p;
    ++f->prepared;
    if (f->reject_load || len != 2 || payload[1] != 0xa1)
        return 0;
    unsigned char *isolated = malloc(1);
    assert(isolated);
    *isolated = payload[0];
    *plan = isolated;
    return 1;
}

static void commit(void *ctx, void *plan)
{
    Fixture *f = ctx;
    f->value = *(unsigned char *)plan;
    ++f->committed;
}

static void discard(void *ctx, void *plan)
{
    Fixture *f = ctx;
    ++f->discarded;
    free(plan);
}

static RgdsStateResult op(const RgdsStatePort *port, RgdsStateOp which, unsigned slot)
{
    RgdsStateRequest request = {0};
    assert(rgds_state_request(port, &request, which, slot) == RGDS_STATE_OK);
    const RgdsStateResult result = rgds_state_service(port, &request, 1);
    assert(rgds_state_service(port, &request, 1) == RGDS_STATE_IDLE);
    return result;
}

static void unchanged(int d, const unsigned char orig[HEADER_BYTES + 2])
{
    unsigned char now[HEADER_BYTES + 3];
    int fd = openat(d, slot_one, O_RDONLY);
    assert(fd >= 0);
    assert(read(fd, now, sizeof now) == HEADER_BYTES + 2);
    assert(!memcmp(now, orig, HEADER_BYTES + 2));
    assert(!close(fd));
}

int main(void)
{
    char scratch[] = "/tmp/rgds-state-test.XXXXXX";
    assert(mkdtemp(scratch));
    const int d = open(scratch, O_RDONLY | O_DIRECTORY);
    assert(d >= 0);
    Fixture fixture = { .value = 42 };
    const RgdsStatePort port = {
        .identity = { RGDS_STATE_ABI_AARCH64_LE_LP64, 1, "testgame", {1}, {2} },
        .backend = { capture, prepare, commit, discard },
        .context = &fixture, .payload_limit = 8, .directory_fd = d,
    };
    RgdsStateRequest request = {0};
    RgdsStatePort wrong = port;
    memset(&wrong.backend, 0, sizeof wrong.backend);
    assert(!rgds_state_supported(&wrong));
    assert(rgds_state_request(&wrong, &request, RGDS_STATE_SAVE, 1) == RGDS_STATE_UNSUPPORTED);
    assert(rgds_state_request(&port, &request, RGDS_STATE_SAVE, 10) == RGDS_STATE_INVALID);
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_EMPTY);
    assert(rgds_state_request(&port, &request, RGDS_STATE_SAVE, 1) == RGDS_STATE_OK);
    assert(rgds_state_request(&port, &request, RGDS_STATE_LOAD, 1) == RGDS_STATE_BUSY);
    assert(rgds_state_service(&port, &request, 0) == RGDS_STATE_BUSY);
    assert(!fixture.captured && !fixture.prepared);
    assert(faccessat(d, slot_one, F_OK, 0) == -1);
    assert(rgds_state_service(&port, &request, 1) == RGDS_STATE_OK);
    assert(fixture.captured == 1);
    assert(rgds_state_service(&port, &request, 1) == RGDS_STATE_IDLE);
    unsigned char orig[HEADER_BYTES + 2];
    int fd = openat(d, slot_one, O_RDONLY);
    assert(fd >= 0);
    assert(read(fd, orig, sizeof orig) == (ssize_t)sizeof orig);
    assert(!close(fd));
    assert(!memcmp(orig, "RGDSSTAT", 8));
    assert(orig[8] == 1 && orig[12] == HEADER_BYTES && orig[92] == 2);
    assert(orig[HEADER_BYTES] == 42 && orig[HEADER_BYTES + 1] == 0xa1);

    fixture.value = 99;
    fixture.reject_capture = 1;
    assert(op(&port, RGDS_STATE_SAVE, 1) == RGDS_STATE_BACKEND);
    fixture.reject_capture = 0;
    fixture.overlong = 1;
    assert(op(&port, RGDS_STATE_SAVE, 1) == RGDS_STATE_LIMIT);
    fixture.overlong = 0;
    unchanged(d, orig);

    /* Partial write from an actual OS error preserves the previous entry. */
    struct rlimit old, cap;
    assert(getrlimit(RLIMIT_FSIZE, &old) == 0);
    cap = old;
    cap.rlim_cur = 4;
    assert(setrlimit(RLIMIT_FSIZE, &cap) == 0);
    void (*prev_signal)(int) = signal(SIGXFSZ, SIG_IGN);
    assert(prev_signal != SIG_ERR);
    assert(op(&port, RGDS_STATE_SAVE, 1) == RGDS_STATE_IO);
    assert(setrlimit(RLIMIT_FSIZE, &old) == 0);
    assert(signal(SIGXFSZ, prev_signal) != SIG_ERR);
    unchanged(d, orig);

    wrong = port;
    wrong.identity.game[0] ^= 1;
    assert(op(&wrong, RGDS_STATE_LOAD, 1) == RGDS_STATE_MISMATCH);
    wrong = port;
    wrong.identity.schema++;
    assert(op(&wrong, RGDS_STATE_LOAD, 1) == RGDS_STATE_MISMATCH);
    wrong = port;
    wrong.identity.rom_sha1[19] ^= 1;
    assert(op(&wrong, RGDS_STATE_LOAD, 1) == RGDS_STATE_MISMATCH);
    wrong = port;
    wrong.identity.build_sha256[31] ^= 1;
    assert(op(&wrong, RGDS_STATE_LOAD, 1) == RGDS_STATE_MISMATCH);
    assert(fixture.prepared == 0 && fixture.value == 99);

    fixture.reject_load = 1;
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_BACKEND);
    assert(fixture.prepared == 1 && fixture.committed == 0 && fixture.value == 99);
    fixture.reject_load = 0;
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_OK);
    assert(fixture.prepared == 2 && fixture.committed == 1 && fixture.discarded == 1 && fixture.value == 42);

    fd = openat(d, slot_one, O_RDWR);
    assert(fd >= 0);
    const unsigned char bad = 0;
    assert(pwrite(fd, &bad, 1, HEADER_BYTES) == 1);
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_CORRUPT);
    assert(pwrite(fd, orig + HEADER_BYTES, 1, HEADER_BYTES) == 1);
    assert(pwrite(fd, &bad, 1, 8) == 1);
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_CORRUPT);
    assert(pwrite(fd, orig + 8, 1, 8) == 1);
    assert(ftruncate(fd, HEADER_BYTES + 40) == 0);
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_LIMIT);
    assert(ftruncate(fd, HEADER_BYTES + 1) == 0);
    assert(op(&port, RGDS_STATE_LOAD, 1) == RGDS_STATE_CORRUPT);
    assert(close(fd) == 0);
    assert(fixture.prepared == 2);

    assert(op(&port, RGDS_STATE_SAVE, RGDS_STATE_AUTO_SLOT) == RGDS_STATE_OK);
    assert(symlinkat(slot_one, d, "state-2.rgstate") == 0);
    assert(op(&port, RGDS_STATE_LOAD, 2) == RGDS_STATE_IO);
    assert(mkfifoat(d, "state-3.rgstate", 0600) == 0);
    assert(op(&port, RGDS_STATE_LOAD, 3) == RGDS_STATE_CORRUPT);
    assert(mkdirat(d, "state-4.rgstate", 0700) == 0);
    assert(op(&port, RGDS_STATE_SAVE, 4) == RGDS_STATE_IO);
    for (unsigned i = 0; i <= 4; ++i) {
        char path[32];
        assert(snprintf(path, sizeof path, "state-%u.rgstate", i) > 0);
        assert(unlinkat(d, path, i == 4 ? AT_REMOVEDIR : 0) == 0);
    }
    assert(close(d) == 0);
    assert(rmdir(scratch) == 0); /* failed saves left no temp files */
    puts("native state envelope and safe-boundary tests passed");
    return 0;
}
