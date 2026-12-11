#include "xrdhover/chirp_sink.hh"

#include <gtest/gtest.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

namespace {

pid_t SpawnSleep() {
    pid_t pid = fork();
    if (pid == 0) {
        execlp("sleep", "sleep", "30", nullptr);
        _exit(127);
    }
    return pid;
}

// Kills a leftover sleep only when this process still owns it.
class SleepGuard {
public:
    explicit SleepGuard(pid_t pid) : pid_(pid) {}
    ~SleepGuard() {
        if (pid_ <= 0) return;
        int status = 0;
        for (;;) {
            const pid_t rc = waitpid(pid_, &status, WNOHANG);
            if (rc == pid_ || (rc < 0 && errno == ECHILD)) return;
            if (rc == 0) break;
            if (errno != EINTR) break;
        }
        kill(pid_, SIGKILL);
        while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {
        }
    }
    SleepGuard(const SleepGuard&) = delete;
    SleepGuard& operator=(const SleepGuard&) = delete;

private:
    pid_t pid_;
};

class AlarmGuard {
public:
    explicit AlarmGuard(unsigned seconds) { alarm(seconds); }
    ~AlarmGuard() { alarm(0); }
    AlarmGuard(const AlarmGuard&) = delete;
    AlarmGuard& operator=(const AlarmGuard&) = delete;
};

TEST(ChirpReap, BoundedWaitReturnsWithinAboutThreeSeconds) {
    const pid_t pid = SpawnSleep();
    ASSERT_GT(pid, 0);
    SleepGuard guard(pid);
    AlarmGuard alarm_guard(5);

    const auto start = std::chrono::steady_clock::now();
    const xrdhover::ChirpWaitResult result =
        xrdhover::WaitChirpChild(pid, std::chrono::seconds(1));
    const auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_LT(elapsed, std::chrono::seconds(3));
    EXPECT_LT(result.stuck, 0);
    int status = 0;
    const pid_t rc = waitpid(pid, &status, WNOHANG);
    EXPECT_EQ(rc, -1);
    EXPECT_EQ(errno, ECHILD);
}

TEST(ChirpReap, SecondCallDoesNotSpawnWhilePidIsAlive) {
    const pid_t pid = SpawnSleep();
    ASSERT_GT(pid, 0);
    SleepGuard guard(pid);

    pid_t stuck = pid;
    EXPECT_FALSE(xrdhover::ChirpChildFinished(&stuck));
    EXPECT_EQ(stuck, pid);

    ASSERT_EQ(kill(pid, SIGKILL), 0);
    bool finished = false;
    for (int i = 0; i < 50; ++i) {
        if (xrdhover::ChirpChildFinished(&stuck)) {
            finished = true;
            break;
        }
        usleep(20000);
    }
    EXPECT_TRUE(finished);
    EXPECT_LT(stuck, 0);
}

}  // namespace
