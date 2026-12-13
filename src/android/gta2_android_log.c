/* GTA2 on Android (docs/android.md): the log. An app's stdout and stderr go
 * nowhere, so both become a pipe; one thread reads it and writes each line to
 * logcat (tag GTA2, INFO) and to files/log/gta2-last.log, flushed per line,
 * which tools/android/log.sh pulls. The previous run's file is kept as
 * gta2-prev.log.
 *
 * A fatal error (win32hle's hle_fatal) ends in abort(). Its last line is
 * still in the pipe then, so a SIGABRT handler closes the write end, waits
 * (at most 2 s) for the thread to write what is left, and hands the signal
 * to the handler it replaced (the system's crash reporter). */
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "gta2_android_log.h"

#define TAG "GTA2"

static FILE *s_file;
static int s_pipe[2] = { -1, -1 };
static int s_saved_out = -1, s_saved_err = -1;
static pthread_t s_thread;
static int s_running;
static volatile sig_atomic_t s_done;
static struct sigaction s_old_abrt;

static void emit(char *line, size_t n) {
    line[n] = 0;
    __android_log_write(ANDROID_LOG_INFO, TAG, line);
    if (s_file) {
        fwrite(line, 1, n, s_file);
        fputc('\n', s_file);
        fflush(s_file);
    }
}

static void *pump(void *arg) {
    (void)arg;
    char buf[4096], line[4096];
    size_t len = 0;
    for (;;) {
        ssize_t n = read(s_pipe[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') { emit(line, len); len = 0; continue; }
            line[len++] = buf[i];
            if (len == sizeof line - 1) { emit(line, len); len = 0; }   /* an overlong line goes in pieces */
        }
    }
    if (len) emit(line, len);                                         /* a last line with no newline */
    s_done = 1;
    return NULL;
}

static void on_abort(int sig, siginfo_t *info, void *ctx) {
    close(STDOUT_FILENO);                                             /* every write end shut: the thread reads to EOF */
    close(STDERR_FILENO);
    close(s_pipe[1]);
    struct timespec tick = { 0, 10 * 1000 * 1000 };
    for (int i = 0; i < 200 && !s_done; i++) nanosleep(&tick, NULL);
    sigaction(SIGABRT, &s_old_abrt, NULL);
    if (s_old_abrt.sa_flags & SA_SIGINFO) {
        if (s_old_abrt.sa_sigaction) s_old_abrt.sa_sigaction(sig, info, ctx);
    } else if (s_old_abrt.sa_handler != SIG_DFL && s_old_abrt.sa_handler != SIG_IGN) {
        s_old_abrt.sa_handler(sig);
    }
    /* Returning: abort() raises SIGABRT again with the default action. */
}

int gta2_android_log_start(const char *files_dir) {
    char dir[1024], last[1100], prev[1100];
    snprintf(dir, sizeof dir, "%s/log", files_dir);
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
        __android_log_print(ANDROID_LOG_ERROR, TAG, "cannot make %s: %s", dir, strerror(errno));
    snprintf(last, sizeof last, "%s/gta2-last.log", dir);
    snprintf(prev, sizeof prev, "%s/gta2-prev.log", dir);
    if (rename(last, prev) != 0 && errno != ENOENT)
        __android_log_print(ANDROID_LOG_ERROR, TAG, "cannot keep %s as %s: %s", last, prev, strerror(errno));
    s_file = fopen(last, "w");
    if (!s_file) __android_log_print(ANDROID_LOG_ERROR, TAG, "cannot write %s: %s (logcat only)", last, strerror(errno));

    if (pipe2(s_pipe, O_CLOEXEC) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "no log pipe: %s", strerror(errno));
        return -1;
    }
    s_saved_out = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    s_saved_err = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    dup2(s_pipe[1], STDOUT_FILENO);
    dup2(s_pipe[1], STDERR_FILENO);
    int err = pthread_create(&s_thread, NULL, pump, NULL);
    if (err) {
        dup2(s_saved_out, STDOUT_FILENO);
        dup2(s_saved_err, STDERR_FILENO);
        close(s_pipe[0]);
        close(s_pipe[1]);
        __android_log_print(ANDROID_LOG_ERROR, TAG, "no log thread: %s", strerror(err));
        return -1;
    }
    s_running = 1;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_abort;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGABRT, &sa, &s_old_abrt);
    return 0;
}

void gta2_android_log_stop(void) {
    if (!s_running) return;
    s_running = 0;
    sigaction(SIGABRT, &s_old_abrt, NULL);
    fflush(stdout);
    fflush(stderr);
    dup2(s_saved_out, STDOUT_FILENO);                                 /* fds 1 and 2 as they were: the pipe's last writers gone */
    dup2(s_saved_err, STDERR_FILENO);
    close(s_pipe[1]);
    pthread_join(s_thread, NULL);
    close(s_pipe[0]);
    if (s_file) fclose(s_file);
    s_file = NULL;
}
