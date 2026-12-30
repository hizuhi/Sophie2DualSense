#pragma once
#include <atomic>
#include <string>
#include <thread>
#include "engine.h"

namespace s2ds {

class IpcServer {
public:
    explicit IpcServer(HapticsEngine& engine);
    ~IpcServer();

    void Start();
    void Stop();

private:
    void ServerLoop();
    std::string HandleCommand(const std::string& line);
    std::string BuildPollJson(uint64_t afterSeq, bool includeConfig);

    HapticsEngine& engine_;
    std::atomic<bool> running_{false};
    void* stopEvent_ = nullptr; // Win32 HANDLE for instant overlapped shutdown
    std::thread thread_;
};

} // namespace s2ds
