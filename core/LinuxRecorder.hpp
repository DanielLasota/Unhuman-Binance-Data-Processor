#pragma once

#include "core/FlightRecorder.hpp"
#include "utils/TimeUtils.hpp"
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>


class LinuxRecorder {
    public:
        LinuxRecorder() {
            int sockets[2];
            if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) {
                std::cout << getUtcIsoTs() << " FlightRecorder unavailable socketError=" << errno << '\n';
                return;
            }
            posix_spawn_file_actions_t actions;
            const auto *tracing = std::getenv("UBDP_KERNEL_TRACE");
            const bool traceKernel = tracing && std::string_view(tracing) == "1";
            auto error = posix_spawn_file_actions_init(&actions);
            if (!error) {
                error = posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO);
                if (!error) {
                    char python[] = "/usr/bin/python3";
                    char isolate[] = "-I";
                    char script[] = UBDP_RECORDER_PATH;
                    char kernel[] = "--kernel";
                    char *args[] = {python, isolate, script, traceKernel ? kernel : nullptr, nullptr};
                    char path[] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin";
                    char locale[] = "LC_ALL=C";
                    char *environment[] = {path, locale, nullptr};
                    error = posix_spawn(&pid, python, &actions, nullptr, args, environment);
                }
                posix_spawn_file_actions_destroy(&actions);
            }
            ::close(sockets[1]);
            if (error) {
                ::close(sockets[0]);
                std::cout << getUtcIsoTs() << " FlightRecorder unavailable spawnError=" << error << '\n';
                return;
            }
            FlightRecorder::channel = sockets[0];
            if (traceKernel) {
                pollfd ready{FlightRecorder::channel, POLLIN, 0};
                char reply = 0;
                if (poll(&ready, 1, 5000) <= 0 || recv(FlightRecorder::channel, &reply, 1, MSG_DONTWAIT) != 1 ||
                    reply != '1')
                    std::cout << getUtcIsoTs() << " FlightRecorder kernel tracing startup unconfirmed\n";
            }
        }

        LinuxRecorder(const LinuxRecorder &) = delete;
        LinuxRecorder &operator=(const LinuxRecorder &) = delete;

        void check() {
            int status = 0;
            if (pid > 0 && waitpid(pid, &status, WNOHANG) == pid) {
                pid = -1;
                std::cout << getUtcIsoTs() << " FlightRecorder exited status=" << status << '\n';
            }
        }

        ~LinuxRecorder() {
            if (FlightRecorder::active()) {
                FlightRecorder::emit("shutdown", {});
                ::close(FlightRecorder::channel);
                FlightRecorder::channel = -1;
                if (pid > 0)
                    waitpid(pid, nullptr, WNOHANG);
            }
        }

    private:
        pid_t pid = -1;
};
