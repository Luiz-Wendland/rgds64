#define _GNU_SOURCE
#include "rgds_launch_guard.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Use the device's volatile filesystem, not the SD card. All cooperating
 * native ports use this same stable inode; never unlink it on shutdown. */
int rgds_launch_claim(void) {
    struct stat st;
    int saved;
    const int fd = open("/tmp/.rgds64-native-play-v1.lock",
                        O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
    if (fd < 0) return -1;
    if (fstat(fd, &st) < 0) {
        saved = errno;
    } else if (!S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_uid != geteuid()) {
        saved = EINVAL;
    } else {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
        saved = errno;
    }
    close(fd);
    errno = saved;
    return -1;
}
/* Keep the old session, and refuse unusual paths (symlinks/devices).
 * The caller holds the device lock through rotation and all log writes. */
static int redirect_package_log(void) {
    const char* const path = "run.log";
    struct stat st;
    int fd;
    if (lstat(path, &st) == 0) {
        char previous[] = "run.previous.XXXXXX";
        if (!S_ISREG(st.st_mode)) {
            errno = EINVAL;
            return -1;
        }
        fd = mkstemp(previous);
        if (fd < 0) return -1;
        close(fd);
        if (rename(path, previous) < 0) {
            const int saved = errno;
            unlink(previous);
            errno = saved;
            return -1;
        }
    } else if (errno != ENOENT) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (fd < 3) {
        const int high = fcntl(fd, F_DUPFD_CLOEXEC, 3);
        const int saved = errno;
        close(fd);
        if (high < 0) {
            errno = saved;
            return -1;
        }
        fd = high;
    }
    const int ok = dup2(fd, STDOUT_FILENO) >= 0 && dup2(fd, STDERR_FILENO) >= 0;
    const int saved = errno;
    close(fd);
    if (ok) return 0;
    errno = saved;
    return -1;
}

/* Registered before main_func, so audio/renderer/profiling cleanup runs
 * first. The game keeps its native process group and play-session lock.
 * No shell interpolation of log contents or paths. */
static void export_perf_report(void) {
    if(access("../rgds-perf-export.sh",R_OK)!=0)return;
    fflush(NULL);
    pid_t child=fork();
    if(child==0){
        execl("/bin/sh","sh","../rgds-perf-export.sh","../run.log",".",(char *)NULL);
        _exit(127);
    }
    if(child<0){perror("performance export fork");return;}
    int status=0;pid_t done;
    do { done=waitpid(child,&status,0); } while(done<0&&errno==EINTR);
    if(done<0||!WIFEXITED(status)||WEXITSTATUS(status)!=0)
        fputs("[rgds-perf] report_export_failed; raw log preserved\n",stderr);
}

/* The package owns its relative state path. Selecting the directory by
 * descriptor prevents redirecting save I/O through a substituted symlink. */
int rgds_launch_enter_package(void) {
    if (redirect_package_log() < 0) return -1;
    if (mkdir("state", 0700) < 0 && errno != EEXIST) return -1;
    const int state = open("state", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (state < 0) return -1;
    const int rc = fchdir(state);
    const int saved = errno;
    close(state);
    if (rc < 0) errno = saved;
    else if(access("../rgds-perf-export.sh",R_OK)==0&&atexit(export_perf_report)!=0)
        fputs("[rgds-perf] report_exit_hook_failed\n",stderr);
    return rc;
}
