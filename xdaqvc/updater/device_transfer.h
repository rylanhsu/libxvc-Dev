#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <thread>

#include "device_query.h"
#include "download_and_verify.h"


namespace xvc::update
{

struct Handshake {
    std::string token;
    std::chrono::system_clock::time_point expires;
};

struct PreparedTransfer {
    std::string transfer_id;
};

struct LogEntry {
    std::string timestamp;
    std::string source;
    std::string level;
    std::string message;
};

using LogCallback = std::function<void(const LogEntry &)>;

// GET http://<host>:<update_port>/handshake
std::optional<Handshake> perform_handshake(const DeviceEndpoint &device);

// POST http://<host>:<update_port>/prepare-transfer
std::optional<PreparedTransfer> prepare_transfer(
    const DeviceEndpoint &device, const Handshake &handshake, const DownloadedArtifact &artifact
);

// POST http://<host>:<update_port>/transfer/<transfer_id>
bool transfer_file_and_apply_update(
    const DeviceEndpoint &device, const Handshake &handshake, const PreparedTransfer &transfer,
    const DownloadedArtifact &artifact, ProgressCallback progress = nullptr
);

// GET http://<host>:<update_port>/stream-logs/<transfer_id>
// Streams server-side update logs until the server ends the stream. The caller
// owns the returned thread and must join it.
std::thread stream_update_logs(
    const DeviceEndpoint &device, const Handshake &handshake, const PreparedTransfer &transfer,
    LogCallback on_log
);

}  // namespace xvc::update
