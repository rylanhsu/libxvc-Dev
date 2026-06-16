#include "cloud_metadata.h"

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>


using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace
{
auto constexpr OK = 200;

std::optional<xvc::update::VersionEntry> parse_single_version(const nlohmann::json &json_entry)
{
    xvc::update::VersionEntry entry;

    auto version = xvc::update::parse_version(json_entry.value("version", ""));
    if (!version) {
        spdlog::warn(
            "Skipping version entry with missing or invalid 'version': {}", json_entry.dump()
        );
        return std::nullopt;
    }
    entry.version = *version;

    entry.platform = json_entry.value("platform", "");
    if (entry.platform.empty()) {
        spdlog::warn("Skipping version entry with missing 'platform': {}", json_entry.dump());
        return std::nullopt;
    }

    entry.environment = json_entry.value("environment", "release");
    entry.status = json_entry.value("status", "stable");
    entry.released_at = json_entry.value("released_at", "");
    entry.changelog = json_entry.value("changelog", "");
    entry.deprecation_reason = json_entry.value("deprecation_reason", "");
    entry.download_base = json_entry.value("download_base", "");

    if (json_entry.contains("files") && json_entry["files"].is_array()) {
        for (const auto &json_file : json_entry["files"]) {
            xvc::update::Artifact artifact;
            artifact.name = json_file.value("name", "");
            artifact.size = json_file.value("size", std::uint64_t{0});
            artifact.sha256 = json_file.value("sha256", "");
            if (artifact.name.empty()) {
                spdlog::warn(
                    "Skipping unnamed artifact in version entry {} ({})",
                    xvc::update::to_string(entry.version),
                    entry.platform
                );
                continue;
            }
            entry.files.push_back(std::move(artifact));
        }
    }

    return entry;
}
}  // namespace


namespace xvc::update
{

std::optional<VersionMatrix> parse_version_matrix(std::string_view json_text)
{
    try {
        auto json = nlohmann::json::parse(json_text);

        VersionMatrix matrix;
        matrix.updated_at = json.value("updated_at", "");

        if (json.contains("latest_release") && json["latest_release"].is_object()) {
            for (const auto &[platform, version_text] : json["latest_release"].items()) {
                if (!version_text.is_string()) {
                    spdlog::warn("latest_release['{}'] is not a string. Skipping.", platform);
                    continue;
                }
                auto version = parse_version(version_text.get<std::string>());
                if (!version) {
                    spdlog::warn(
                        "latest_release['{}'] has invalid version '{}'. Skipping.",
                        platform,
                        version_text.get<std::string>()
                    );
                    continue;
                }
                matrix.latest_release[platform] = *version;
            }
        }

        if (json.contains("versions") && json["versions"].is_array()) {
            for (const auto &json_entry : json["versions"]) {
                if (auto entry = parse_single_version(json_entry)) {
                    matrix.versions.push_back(std::move(*entry));
                }
            }
        }

        return matrix;

    } catch (const nlohmann::json::exception &e) {
        spdlog::error("Failed to parse versions.json: {}", e.what());
        return std::nullopt;
    }
}

std::optional<VersionMatrix> fetch_versions_json(const std::string &cloud_base_url)
{
    if (cloud_base_url.empty()) {
        spdlog::error("Cloud base URL is empty; cannot fetch versions.json");
        return std::nullopt;
    }

    auto url = cloud_base_url;
    if (url.back() != '/') url += '/';
    url += "versions.json";

    constexpr auto MAX_RETRIES = 3;

    // Download to a file first to bypass content-encoding issues with the cloud storage.
    auto temp_file =
        fs::temp_directory_path() /
        fmt::format(
            "versions_{}.json.tmp", std::chrono::system_clock::now().time_since_epoch().count()
        );

    for (int attempt = 1; attempt <= MAX_RETRIES; ++attempt) {
        if (attempt > 1) {
            spdlog::info("Retry attempt {} of {}", attempt, MAX_RETRIES);
            std::this_thread::sleep_for(std::chrono::seconds(attempt - 1));
        }

        try {
            spdlog::info("Fetching versions.json from: {}", url);

            std::ofstream file(temp_file, std::ios::binary | std::ios::trunc);
            if (!file) {
                spdlog::error("Failed to open temporary file for writing: {}", temp_file.string());
                continue;
            }

            auto response =
                cpr::Download(file, cpr::Url{url}, cpr::VerifySsl{false}, cpr::Timeout{5s});
            file.close();

            if (response.status_code != OK) {
                spdlog::error(
                    "Failed to download versions.json: {} ({})",
                    response.status_code,
                    response.error.message
                );
                continue;
            }

            std::ifstream json_file(temp_file, std::ios::binary);
            std::string json_content(
                (std::istreambuf_iterator<char>(json_file)), std::istreambuf_iterator<char>()
            );
            json_file.close();
            fs::remove(temp_file);

            if (json_content.empty()) {
                spdlog::error("Downloaded versions.json is empty");
                continue;
            }

            return parse_version_matrix(json_content);

        } catch (const std::exception &e) {
            spdlog::error("Error fetching versions.json: {}", e.what());
        }
    }

    std::error_code ec;
    fs::remove(temp_file, ec);

    spdlog::error("Failed to fetch versions.json after {} attempts", MAX_RETRIES);
    return std::nullopt;
}

std::optional<VersionEntry> select_latest_release(
    const VersionMatrix &matrix, const std::string &platform
)
{
    auto latest = matrix.latest_release.find(platform);
    if (latest == matrix.latest_release.end()) {
        spdlog::info("No latest release listed for platform '{}'", platform);
        return std::nullopt;
    }

    spdlog::info("Latest release for platform '{}' is {}", platform, to_string(latest->second));
    return select_exact_release(matrix, platform, latest->second);
}

std::optional<VersionEntry> select_exact_release(
    const VersionMatrix &matrix, const std::string &platform, const Version &version,
    bool allow_deprecated
)
{
    const VersionEntry *selected = nullptr;

    for (const auto &entry : matrix.versions) {
        if (entry.platform != platform || !is_equal(entry.version, version)) continue;

        if (entry.status == "deprecated" && !allow_deprecated) {
            spdlog::warn(
                "Skipping deprecated version {} for platform '{}'{}",
                to_string(entry.version),
                platform,
                entry.deprecation_reason.empty() ? "" : ": " + entry.deprecation_reason
            );
            continue;
        }

        // Prefer the "release" entry when the same version exists in several environments.
        if (!selected || (selected->environment != "release" && entry.environment == "release")) {
            selected = &entry;
        }
    }

    if (!selected) {
        spdlog::warn(
            "No selectable version entry for platform '{}', version {}",
            platform,
            to_string(version)
        );
        return std::nullopt;
    }

    return *selected;
}

}  // namespace xvc::update
