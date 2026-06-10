struct Handshake{
    std::string token,
    std::chrono::system_clock::time_point expires,
}

struct PreparedTransfer {
    std::string transfer_id,
}

struct LogEntry {
    std::string timestamp,
    std::string source,
    std::string level,
    std::string message,
}


std::optional<Handshake> perform_handshake(const DeviceEndpoint& device);

std::optional<PreparedTransfer> prepare_transfer(
    const DeviceEndpoint& device,
    const Handshake& handshake,
    const DownloadedArtifact& artifact,
)

using PorgressCallbakc = std::function<bool(std::uint64_t done, std::uint64_t total)>

bool transfer_file_and_apply_update(
    const DeviceEndpoint& device_endpoint,
    const Handshake& handshake,
    const PreparedTransfer& transfer,
    const std::filesystem::path& file,
    ProgressCallback progress_callback = nullptr,
);

using LogCallback = std::function<void(const LogEntry&)>;

std::thread stream_update_logs(
    const DeviceEndpoint& device_endpoint,
    const Handshake& handshake,
    const PreparedTransfer& transfer,
    LogCallback on_log_callback
);
