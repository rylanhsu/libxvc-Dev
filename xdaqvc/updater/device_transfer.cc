#include "device_transfer.h"

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>


using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace
{
auto constexpr OK = 200;
}


namespace xvc::update
{

std::optional<Handshake> perform_handshake(const DeviceEndpoint &device)
{
    auto url = fmt::format("http://{}:{}/handshake", device.host, device.update_port);

    try {
        spdlog::info("Attempting handshake with update service at {}", url);
        auto response =
            cpr::Get(cpr::Url{url}, cpr::Timeout{2s}, cpr::Header{{"User-Agent", "XVC-Client"}});

        if (response.status_code != OK) {
            spdlog::error(
                "Handshake failed with status code: {} ({})",
                response.status_code,
                response.error.message
            );
            return std::nullopt;
        }

        auto json = nlohmann::json::parse(response.text);
        if (json.value("status", "") != "ready") {
            spdlog::error("Update service is not ready for handshake: {}", response.text);
            return std::nullopt;
        }

        Handshake handshake;
        handshake.token = json.at("token").get<std::string>();

        auto expire_timestamp = json.at("expires").get<std::int64_t>();
        handshake.expires = std::chrono::system_clock::from_time_t(expire_timestamp);

        auto now = std::chrono::system_clock::now();
        spdlog::info(
            "Handshake successful. Token expires in {} seconds",
            std::chrono::duration_cast<std::chrono::seconds>(handshake.expires - now).count()
        );
        return handshake;

    } catch (const std::exception &e) {
        spdlog::error("Handshake with {} failed: {}", url, e.what());
        return std::nullopt;
    }
}

std::optional<PreparedTransfer> prepare_transfer(
    const DeviceEndpoint &device, const Handshake &handshake, const DownloadedArtifact &artifact
)
{
    auto url = fmt::format("http://{}:{}/prepare-transfer", device.host, device.update_port);

    try {
        nlohmann::json request_body = {
            {"filename", artifact.path.filename().string()},
            {"file_hash", artifact.artifact.sha256},
            {"file_size", artifact.artifact.size}
        };

        auto response = cpr::Post(
            cpr::Url{url},
            cpr::Header{
                {"Authorization", fmt::format("Bearer {}", handshake.token)},
                {"Content-Type", "application/json"}
            },
            cpr::Body{request_body.dump()},
            cpr::Timeout{5s}
        );

        if (response.status_code == OK) {
            auto json = nlohmann::json::parse(response.text);
            if (json.value("status", "") == "ready") {
                PreparedTransfer transfer{json.at("transfer_id").get<std::string>()};
                spdlog::info("Transfer prepared. Transfer ID: {}", transfer.transfer_id);
                return transfer;
            }
        }

        spdlog::error("Failed to prepare transfer: {} ({})", response.text, response.status_code);
        return std::nullopt;

    } catch (const std::exception &e) {
        spdlog::error("Error preparing transfer with {}: {}", url, e.what());
        return std::nullopt;
    }
}

bool transfer_file_and_apply_update(
    const DeviceEndpoint &device, const Handshake &handshake, const PreparedTransfer &transfer,
    const DownloadedArtifact &artifact, ProgressCallback progress
)
{
    const auto &file_path = artifact.path;

    try {
        std::error_code ec;
        if (!fs::is_regular_file(file_path, ec)) {
            spdlog::error("File does not exist or is not a regular file: {}", file_path.string());
            return false;
        }
        auto file_size = std::uint64_t{fs::file_size(file_path, ec)};
        if (ec || file_size == 0) {
            spdlog::error("File is empty or unreadable: {}", file_path.string());
            return false;
        }

        auto url = fmt::format(
            "http://{}:{}/transfer/{}", device.host, device.update_port, transfer.transfer_id
        );

        cpr::Multipart multipart{};
        multipart.parts.emplace_back("file", cpr::File{file_path.string()});

        bool cancelled = false;
        std::uint64_t last_reported = std::numeric_limits<std::uint64_t>::max();
        auto progress_wrapper = [&progress, &cancelled, &last_reported, file_size](
                                    [[maybe_unused]] size_t download_total,
                                    [[maybe_unused]] size_t download_now,
                                    [[maybe_unused]] size_t upload_total,
                                    size_t upload_now,
                                    [[maybe_unused]] intptr_t userdata
                                ) -> bool {
            if (!progress) return true;
            auto done = std::min(std::uint64_t{upload_now}, file_size);
            if (done == last_reported) return true;  // Only report when progress changes
            last_reported = done;
            if (!progress(done, file_size)) {
                cancelled = true;
                return false;  // Abort transfer
            }
            return true;
        };

        auto response = cpr::Post(
            cpr::Url{url},
            cpr::Header{{"Authorization", fmt::format("Bearer {}", handshake.token)}},
            multipart,
            progress ? cpr::ProgressCallback{progress_wrapper} : cpr::ProgressCallback{},
            cpr::Timeout{90s}
        );

        if (cancelled) {
            spdlog::warn("Transfer of {} cancelled", file_path.string());
            return false;
        }

        if (response.status_code != OK) {
            spdlog::error(
                "File transfer and server update failed with status code: {} ({})",
                response.status_code,
                response.text
            );
            return false;
        }

        auto json = nlohmann::json::parse(response.text);
        return json.value("status", "") == "success";

    } catch (const std::exception &e) {
        spdlog::error(
            "File transfer and server update failed for file '{}' (transfer_id: {}): {}",
            file_path.string(),
            transfer.transfer_id,
            e.what()
        );
        return false;
    }
}

std::thread stream_update_logs(
    const DeviceEndpoint &device, const Handshake &handshake, const PreparedTransfer &transfer,
    LogCallback on_log
)
{
    auto url = fmt::format(
        "http://{}:{}/stream-logs/{}", device.host, device.update_port, transfer.transfer_id
    );

    return std::thread([url, token = handshake.token, on_log = std::move(on_log)]() {
        spdlog::info("Connecting to update log stream: {}", url);

        // Process one SSE event. Returns false to stop the stream.
        auto process_event = [&on_log](const std::string &event_str) -> bool {
            if (event_str.rfind("data: ", 0) != 0) {
                // Ignore SSE comments (lines starting with ':')
                if (!event_str.empty() && event_str[0] != ':') {
                    spdlog::warn("Malformed event on update log stream: '{}'", event_str);
                }
                return true;
            }

            auto json_str = event_str.substr(6);  // Skip "data: "
            try {
                auto json_log = nlohmann::json::parse(json_str);
                LogEntry entry;
                entry.timestamp = json_log.value("timestamp", "");
                entry.source = json_log.value("source", "");
                entry.level = json_log.value("level", "");
                entry.message = json_log.value("message", "");

                if (entry.message == "__STREAM_END__") {
                    spdlog::info("Update log stream ended by server");
                    return false;
                }

                if (on_log) on_log(entry);
            } catch (const std::exception &e) {
                spdlog::error(
                    "Failed to process update log entry: {}. Data: '{}'", e.what(), json_str
                );
            }
            return true;
        };

        std::string buffer;
        auto write_callback = [&buffer, &process_event](std::string data, intptr_t) -> bool {
            buffer += data;
            size_t pos;
            // Process complete "data: ...\n\n" blocks
            while ((pos = buffer.find("\n\n")) != std::string::npos) {
                auto event_str = buffer.substr(0, pos);
                buffer.erase(0, pos + 2);
                if (!process_event(event_str)) return false;  // Stop the stream
            }
            return true;
        };

        auto response = cpr::Get(
            cpr::Url{url},
            cpr::Header{
                {"Authorization", fmt::format("Bearer {}", token)}, {"Accept", "text/event-stream"}
            },
            cpr::WriteCallback{write_callback},
            // No timeout for the connection itself; rely on the stream ending or
            // the server closing the connection.
            cpr::Timeout{0}
        );

        // Process any trailing data left in the buffer after the stream closed
        if (!buffer.empty()) process_event(buffer);

        if (response.status_code != OK && response.status_code != 0) {
            spdlog::warn(
                "Update log stream ended with status {}: {}",
                response.status_code,
                response.error.message
            );
        } else {
            spdlog::info("Update log stream closed");
        }
    });
}

}  // namespace xvc::update
