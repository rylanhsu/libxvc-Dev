#include "device_query.h"

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <nlohmann/json.hpp>


using namespace std::chrono_literals;

namespace
{
auto constexpr OK = 200;
}


namespace xvc::update
{

std::optional<Version> get_device_version(const DeviceEndpoint &device)
{
    auto url = fmt::format("http://{}:{}/api_version", device.host, device.server_port);

    try {
        auto response = cpr::Get(cpr::Url{url}, cpr::Timeout{5s});

        if (response.status_code != OK) {
            spdlog::error(
                "Failed to get device version from {}: {} ({})",
                url,
                response.status_code,
                response.error.message
            );
            return std::nullopt;
        }

        auto json = nlohmann::json::parse(response.text);
        if (!json.contains("version") || !json["version"].is_string()) {
            spdlog::error("Device version response missing 'version' field: {}", response.text);
            return std::nullopt;
        }

        auto version_text = json["version"].get<std::string>();
        auto version = parse_version(version_text);
        if (!version) {
            spdlog::error("Failed to parse device version '{}' from {}", version_text, url);
        }
        return version;

    } catch (const std::exception &e) {
        spdlog::error("Error getting device version from {}: {}", url, e.what());
        return std::nullopt;
    }
}

}  // namespace xvc::update
