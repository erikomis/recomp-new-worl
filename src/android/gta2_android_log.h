/* GTA2 on Android (docs/android.md): stdout and stderr, which go nowhere in
 * an app, through a pipe to logcat (tag GTA2) and to files/log/gta2-last.log. */
#ifndef GTA2_ANDROID_LOG_H
#define GTA2_ANDROID_LOG_H

/* Keeps the last run's log as files/log/gta2-prev.log, opens a new
 * gta2-last.log, points fds 1 and 2 at a pipe and starts the thread that
 * writes each line to logcat (INFO) and to the file, flushed per line.
 * 0 on success; -1 (said on logcat) when the pipe or the thread cannot be made.
 * A log file that cannot be written is said on logcat, which still gets every line. */
int gta2_android_log_start(const char *files_dir);

/* Flushes stdio, closes the pipe's write end (fds 1 and 2 back where they
 * were) and joins the thread, so the last lines are in the file before exit. */
void gta2_android_log_stop(void);

#endif
