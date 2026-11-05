#include "output_capture.h"
#include "../common/net.h"
#include "../common/logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>

static void remove_tree_recursive(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) {
        unlink(path);
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char child[512];
        snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);

        struct stat st;
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            remove_tree_recursive(child);
        } else {
            unlink(child);
        }
    }
    closedir(dir);
    rmdir(path);
}

void worker_remove_job_dir(const char *dir_path) {
    if (dir_path && strncmp(dir_path, "/tmp/osn_job_", 13) == 0) {
        remove_tree_recursive(dir_path);
    }
}

int worker_prepare_job_dir(int32_t job_id, char *out_dir, size_t dir_sz,
                           char *out_log_path, size_t log_sz) {
    snprintf(out_dir, dir_sz, "/tmp/osn_job_%d", job_id);
    snprintf(out_log_path, log_sz, "%s/output.log", out_dir);

    /* Clear any stale leftover directory from an earlier crash */
    worker_remove_job_dir(out_dir);

    if (mkdir(out_dir, 0755) < 0) {
        perror("mkdir(/tmp/osn_job_<id>)");
        return -1;
    }

    /* Pre-create output.log so the parent poller never hits ENOENT */
    int fd = open(out_log_path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        perror("open(output.log)");
        worker_remove_job_dir(out_dir);
        return -1;
    }
    close(fd);
    return 0;
}

int worker_redirect_child_io(const char *log_path) {
    int log_fd = open(log_path, O_CREAT | O_WRONLY | O_APPEND, 0644);
    if (log_fd < 0) {
        return -1;
    }

    /* Redirect stdin from /dev/null so jobs never read worker's terminal stdin */
    int null_fd = open("/dev/null", O_RDONLY);
    if (null_fd >= 0) {
        dup2(null_fd, STDIN_FILENO);
        if (null_fd > STDERR_FILENO) close(null_fd);
    }

    if (dup2(log_fd, STDOUT_FILENO) < 0 || dup2(log_fd, STDERR_FILENO) < 0) {
        close(log_fd);
        return -1;
    }

    if (log_fd > STDERR_FILENO) {
        close(log_fd);
    }
    return 0;
}

int worker_stream_new_log_bytes(int sockfd, ActiveWorkerJob *job) {
    int fd = open(job->log_path, O_RDONLY);
    if (fd < 0) {
        return 0; /* File not yet created or already cleaned up */
    }

    if (lseek(fd, job->read_offset, SEEK_SET) < 0) {
        close(fd);
        return 0;
    }

    uint8_t packet_buf[sizeof(MsgWorkerLogHdr) + LOG_CHUNK_MAX];
    MsgWorkerLogHdr *hdr = (MsgWorkerLogHdr *)packet_buf;
    uint8_t *data_ptr = packet_buf + sizeof(MsgWorkerLogHdr);

    while (1) {
        ssize_t n = read(fd, data_ptr, LOG_CHUNK_MAX);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) {
            break; /* Caught up to current EOF */
        }

        hdr->job_id = htonl((uint32_t)job->job_id);
        hdr->data_len = htonl((uint32_t)n);

        uint32_t total_len = (uint32_t)(sizeof(MsgWorkerLogHdr) + (size_t)n);
        if (send_packet(sockfd, MSG_WORKER_LOG_CHUNK, packet_buf, total_len) < 0) {
            close(fd);
            return -1; /* Scheduler socket disconnected */
        }

        job->read_offset += n;
    }

    close(fd);
    return 0;
}

int worker_poll_all_job_logs(int sockfd, ActiveWorkerJob *jobs, int max_jobs) {
    for (int i = 0; i < max_jobs; i++) {
        if (!jobs[i].active) continue;
        if (worker_stream_new_log_bytes(sockfd, &jobs[i]) < 0) {
            return -1;
        }
    }
    return 0;
}

int worker_finalize_and_cleanup_job(int sockfd, ActiveWorkerJob *job,
                                    int wait_status, bool wall_timeout) {
    /* 1. Flush any final unread bytes written right before process exit */
    if (worker_stream_new_log_bytes(sockfd, job) < 0) {
        worker_remove_job_dir(job->job_dir);
        job->active = false;
        return -1;
    }

    /* 2. Build and send final completion/failure report */
    MsgWorkerJobDone done;
    memset(&done, 0, sizeof(done));
    done.job_id = htonl((uint32_t)job->job_id);
    done.timed_out = wall_timeout ? 1 : 0;

    if (wall_timeout) {
        done.exit_code = htonl((uint32_t)-1);
        done.term_signal = htonl((uint32_t)SIGKILL);
        snprintf(done.reason, sizeof(done.reason),
                 "Wall-clock timeout exceeded (%ds limit)", job->time_limit_sec);
    } else if (WIFEXITED(wait_status)) {
        int code = WEXITSTATUS(wait_status);
        done.exit_code = htonl((uint32_t)code);
        done.term_signal = 0;
        if (code == 0) {
            snprintf(done.reason, sizeof(done.reason), "Completed (exit code 0)");
        } else {
            snprintf(done.reason, sizeof(done.reason), "Exited with code %d", code);
        }
    } else if (WIFSIGNALED(wait_status)) {
        int sig = WTERMSIG(wait_status);
        done.exit_code = htonl((uint32_t)-1);
        done.term_signal = htonl((uint32_t)sig);
        if (sig == SIGXCPU) {
            done.timed_out = 1;
            snprintf(done.reason, sizeof(done.reason),
                     "Wall-clock timeout exceeded (%ds limit)", job->time_limit_sec);
        } else {
            snprintf(done.reason, sizeof(done.reason), "Killed by signal %d", sig);
        }
    }

    int rc = send_packet(sockfd, MSG_WORKER_JOB_DONE, &done, sizeof(done));

    /* 3. Clean up /tmp/osn_job_<JobID> right after final report goes to scheduler */
    worker_remove_job_dir(job->job_dir);
    job->active = false;

    return rc;
}