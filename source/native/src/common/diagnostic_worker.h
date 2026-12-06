#ifndef DIAGNOSTIC_WORKER_H
#define DIAGNOSTIC_WORKER_H

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <unistd.h>

static inline pid_t launch(const char *const *args,int output) {
    pid_t child=-1;
    // /opt/sys/lib holds the DSI libraries the workers' MOST fallback opens.
    char library_path[] = "LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib";
    char *environment[] = {library_path, 0};
    int error;
#ifdef __QNX__
    // Explicitly pass only stdin, stdout and stderr to the diagnostic process.
    int null = open("/dev/null", O_RDWR);
    error = null < 0 ? errno : 0;
    if (!error) {
        int descriptors[] = {null, output < 0 ? null : output, null};
        struct inheritance flags;
        memset(&flags, 0, sizeof flags);
        flags.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
        sigfillset(&flags.sigdefault);
        sigemptyset(&flags.sigmask);
        child = spawn(args[0], 3, descriptors, &flags,
                           const_cast<char *const *>(args), environment);
        if (child < 0) error = errno;
        close(null);
    }
#else
    posix_spawn_file_actions_t actions;
    error = posix_spawn_file_actions_init(&actions);
    if (!error) {
        error = posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        if (!error) {
            if (output < 0) error=posix_spawn_file_actions_addopen(&actions,1,"/dev/null",O_WRONLY,0);
            else error=posix_spawn_file_actions_adddup2(&actions,output,1);
        }
        if (!error) error = posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0);
        if (!error)
            error = posix_spawn(&child, args[0], &actions, 0,
                                const_cast<char *const *>(args), environment);
        posix_spawn_file_actions_destroy(&actions);
    }
#endif
    return error ? -1 : child;
}

#ifdef __cplusplus
#include <pthread.h>
#include <stdlib.h>
#include <sys/wait.h>

/* Starts a worker on a thread of its own, so the HMI thread never waits in spawn() (a slow flash read of the
   executable, or procnto under load). The job is shared by that thread and the app: whichever lets go last frees
   it. An abandoned job's thread stops and collects the worker itself, so nothing is left behind. */
class AsyncLaunch {
    enum { maxArgs = 8, argSize = 192 };
    struct Job {
        pthread_mutex_t mu;
        char storage[maxArgs][argSize];
        const char *args[maxArgs + 1];
        int output;
        pid_t child;
        bool done, abandoned;
    };
    Job *job_;

    static void *run(void *pointer) {
        Job *job = static_cast<Job *>(pointer);
        const pid_t child = launch(job->args, job->output);
        close(job->output);
        pthread_mutex_lock(&job->mu);
        job->child = child;
        job->done = true;
        const bool abandoned = job->abandoned;
        pthread_mutex_unlock(&job->mu);
        if (abandoned) {
            if (child > 0) { kill(child, SIGTERM); waitpid(child, 0, 0); }
            pthread_mutex_destroy(&job->mu);
            free(job);
        }
        return 0;
    }

public:
    AsyncLaunch() : job_(0) {}
    ~AsyncLaunch() { abandon(); }
    bool pending() const { return job_ != 0; }

    /* Takes ownership of output (the pipe's write end) whether or not the start succeeds. */
    bool start(const char *const *args, int output) {
        abandon();
        Job *job = static_cast<Job *>(calloc(1, sizeof(Job)));
        unsigned count = 0;
        if (!job) { close(output); return false; }
        for (; args[count] && count < maxArgs; ++count) {
            strncpy(job->storage[count], args[count], argSize - 1);
            job->args[count] = job->storage[count];
        }
        job->args[count] = 0;
        job->output = output;
        job->child = -1;
        pthread_attr_t attributes;
        pthread_t thread;
        if (pthread_mutex_init(&job->mu, 0)) { close(output); free(job); return false; }
        if (pthread_attr_init(&attributes)) { close(output); pthread_mutex_destroy(&job->mu); free(job); return false; }
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        const int error = pthread_create(&thread, &attributes, run, job);
        pthread_attr_destroy(&attributes);
        if (error) { close(output); pthread_mutex_destroy(&job->mu); free(job); return false; }
        job_ = job;
        return true;
    }

    /* 0 while the start is still running; then 1 with child set (-1 when it failed). */
    int collect(pid_t &child) {
        if (!job_) return 0;
        pthread_mutex_lock(&job_->mu);
        const bool done = job_->done;
        child = job_->child;
        pthread_mutex_unlock(&job_->mu);
        if (!done) return 0;
        pthread_mutex_destroy(&job_->mu);
        free(job_);
        job_ = 0;
        return 1;
    }

    /* Stops waiting for the start. A worker started after this is stopped and collected by the thread. */
    void abandon() {
        if (!job_) return;
        pthread_mutex_lock(&job_->mu);
        const bool done = job_->done;
        const pid_t child = job_->child;
        if (!done) job_->abandoned = true;
        pthread_mutex_unlock(&job_->mu);
        if (done) {
            if (child > 0) kill(child, SIGTERM);
            pthread_mutex_destroy(&job_->mu);
            free(job_);
        }
        job_ = 0;
    }
};
#endif

#endif
