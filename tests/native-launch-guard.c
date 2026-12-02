#define _GNU_SOURCE
#include "rgds_launch_guard.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>

static char lock_path[256];
int __real_open(const char *, int, ...);

/* Exercise the production flags with a private inode, without acquiring or
 * modifying the lock of another test or a real game. */
int __wrap_open(const char *path, int flags, ...) {
    if (!(flags & O_CREAT)) return __real_open(path, flags);
    va_list ap;
    va_start(ap, flags);
    int mode = va_arg(ap, int);
    va_end(ap);
    if (strcmp(path, "/tmp/.rgds64-native-play-v1.lock") == 0) path = lock_path;
    return __real_open(path, flags, mode);
}

#ifdef TEST_CROSS_PORT
int oot_launch_claim(void);
#else
#define oot_launch_claim rgds_launch_claim
#endif

static void check_contention(int (*holder)(void), int (*contender)(void)) {
    int ready[2], status;
    char signal_byte;
    assert(pipe(ready) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        close(ready[0]);
        int fd = holder();
        assert(fd >= 0 && (fcntl(fd, F_GETFD) & FD_CLOEXEC));
        assert(write(ready[1], "x", 1) == 1);
        for (;;) pause();
    }
    close(ready[1]);
    assert(read(ready[0], &signal_byte, 1) == 1);
    close(ready[0]);
    assert(contender() == -1 && errno == EWOULDBLOCK);
    assert(kill(pid, SIGKILL) == 0);
    assert(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status));
    assert(WTERMSIG(status) == SIGKILL);
    int fd = contender();
    assert(fd >= 0);
    assert(close(fd) == 0);
}

static void check_package(const char *dir) {
    int original = open(".", O_RDONLY | O_DIRECTORY);
    assert(original >= 0 && chdir(dir) == 0);
    assert(mkdir("state", 0700) == 0);
    int save = creat("state/keep.sav", 0600);
    assert(save >= 0 && write(save, "save", 4) == 4 && close(save) == 0);
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(rgds_launch_claim() >= 0);
        assert(rgds_launch_enter_package() == 0);
        assert(access("keep.sav", F_OK) == 0);
        assert(write(STDOUT_FILENO, "out", 3) == 3);
        assert(write(STDERR_FILENO, "err", 3) == 3);
        _exit(0);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    char buf[8] = {0};
    int log = open("run.log", O_RDONLY);
    assert(log >= 0 && read(log, buf, sizeof(buf)) == 6 && !memcmp(buf, "outerr", 6));
    close(log);
    assert(unlink("run.log") == 0);
    assert(symlink("state/keep.sav", "run.log") == 0);
    assert(rgds_launch_enter_package() == -1 && errno == EINVAL);
    assert(unlink("run.log") == 0);
    save = open("state/keep.sav", O_RDONLY);
    assert(save >= 0 && read(save, buf, sizeof(buf)) == 4 && !memcmp(buf, "save", 4));
    close(save);
    assert(unlink("state/keep.sav") == 0);
    assert(rmdir("state") == 0);
    assert(fchdir(original) == 0 && close(original) == 0);
}

int main(void) {
    char dir[] = "/tmp/rgds-native-guard-test.XXXXXX";
    assert(mkdtemp(dir));
    int n = snprintf(lock_path, sizeof(lock_path), "%s/lock", dir);
    assert(n > 0 && (size_t)n < sizeof(lock_path));
    check_contention(rgds_launch_claim, oot_launch_claim);
    check_contention(oot_launch_claim, rgds_launch_claim);
    assert(unlink(lock_path) == 0);
    check_package(dir);
    assert(unlink(lock_path) == 0);
    assert(symlink("missing-target", lock_path) == 0);
    assert(rgds_launch_claim() == -1 && errno == ELOOP);
    assert(unlink(lock_path) == 0);
    assert(rmdir(dir) == 0);
    puts("Native play lock: contention, crash recovery, and symlink rejection passed");
}
