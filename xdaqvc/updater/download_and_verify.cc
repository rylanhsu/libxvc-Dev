#include "download_and_verify.h"

#include <cpr/cpr.h>
#include <fmt/format.h>
#include <openssl/evp.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <memory>
#include <system_error>
#include <thread>


using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace
{
auto constexpr OK = 200;

std::string to_lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return std::tolower(c);
    });
    return text;
}
}  // namespace


namespace xvc::update
{

std::optional<std::string> calculate_sha256(const fs::path &path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        spdlog::error("Failed to open file for hashing: {}", path.string());
        return std::nullopt;
    }

    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> mdctx(
        EVP_MD_CTX_new(), EVP_MD_CTX_free
    );
    if (!mdctx || 1 != EVP_DigestInit_ex(mdctx.get(), EVP_sha256(), nullptr)) {
        spdlog::error("Failed to initialize SHA256 digest");
        return std::nullopt;
    }

    char buffer[64 * 1024];
    while (file.read(buffer, sizeof(buffer)) || file.gcount() > 0) {
        if (1 != EVP_DigestUpdate(mdctx.get(), buffer, file.gcount())) {
            spdlog::error("Failed to update SHA256 digest");
            return std::nullopt;
        }
    }

    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int hash_len = 0;
    if (1 != EVP_DigestFinal_ex(mdctx.get(), hash, &hash_len)) {
        spdlog::error("Failed to finalize SHA256 digest");
        return std::nullopt;
    }

    std::string result;
    result.reserve(hash_len * 2);
    for (unsigned int i = 0; i < hash_len; ++i) {
        fmt::format_to(std::back_inserter(result), "{:02x}", hash[i]);
    }
    return result;
}

bool verify_file(const fs::path &path, const Artifact &artifact)
{
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        spdlog::error("File to verify does not exist or is not a regular file: {}", path.string());
        return false;
    }

    if (artifact.size == 0) {
        spdlog::error(
            "Artifact '{}' has no size in the manifest. Rejecting file {}",
            artifact.name,
            path.string()
        );
        return false;
    }
    auto actual_size = fs::file_size(path, ec);
    if (ec || actual_size != artifact.size) {
        spdlog::error(
            "File size mismatch for {}. Expected: {}, Got: {}",
            path.string(),
            artifact.size,
            ec ? std::string("unknown") : std::to_string(actual_size)
        );
        return false;
    }

    if (artifact.sha256.empty()) {
        spdlog::error(
            "Artifact '{}' has no sha256 in the manifest. Rejecting file {}",
            artifact.name,
            path.string()
        );
        return false;
    }
    auto calculated_hash = calculate_sha256(path);
    if (!calculated_hash) return false;
    if (to_lower(*calculated_hash) != to_lower(artifact.sha256)) {
        spdlog::error(
            "SHA256 mismatch for {}. Expected: {}, Got: {}",
            path.string(),
            artifact.sha256,
            *calculated_hash
        );
        return false;
    }

    return true;
}

std::optional<DownloadedArtifact> download_artifact(
    const VersionEntry &entry, const Artifact &artifact, const fs::path &download_dir,
    ProgressCallback progress
)
{
    if (artifact.name.empty()) {
        spdlog::error("Artifact has no name; cannot download");
        return std::nullopt;
    }
    if (entry.download_base.empty()) {
        spdlog::error(
            "Version entry {} ({}) has no download_base; cannot download artifact '{}'",
            to_string(entry.version),
            entry.platform,
            artifact.name
        );
        return std::nullopt;
    }

    auto url = entry.download_base;
    if (url.back() != '/') url += '/';
    url += artifact.name;

    std::error_code ec;
    fs::create_directories(download_dir, ec);
    if (ec) {
        spdlog::error(
            "Failed to create download directory {}: {}", download_dir.string(), ec.message()
        );
        return std::nullopt;
    }

    auto output_path = download_dir / artifact.name;
    DownloadedArtifact downloaded{artifact, output_path, url};

    if (fs::exists(output_path)) {
        spdlog::info("Found existing local file {}. Verifying...", output_path.string());
        if (verify_file(output_path, artifact)) {
            spdlog::info("Reusing verified local file {}", output_path.string());
            return downloaded;
        }
        spdlog::warn("Existing local file failed verification. Re-downloading.");
        fs::remove(output_path, ec);
    }

    auto temp_path = output_path;
    temp_path += ".part";

    constexpr auto MAX_RETRIES = 3;
    for (int attempt = 1; attempt <= MAX_RETRIES; ++attempt) {
        if (attempt > 1) std::this_thread::sleep_for(std::chrono::seconds(attempt - 1));

        std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
        if (!file) {
            spdlog::error("Failed to open temporary file for writing: {}", temp_path.string());
            return std::nullopt;
        }

        bool cancelled = false;
        auto progress_wrapper = [&progress, &cancelled, &artifact](
                                    size_t download_total,
                                    size_t download_now,
                                    [[maybe_unused]] size_t upload_total,
                                    [[maybe_unused]] size_t upload_now,
                                    [[maybe_unused]] intptr_t userdata
                                ) -> bool {
            if (!progress) return true;
            auto total = download_total > 0 ? std::uint64_t{download_total} : artifact.size;
            if (!progress(download_now, total)) {
                cancelled = true;
                return false;  // Abort transfer
            }
            return true;
        };

        spdlog::info(
            "Downloading {} to {} (attempt {}/{})", url, temp_path.string(), attempt, MAX_RETRIES
        );
        auto response = cpr::Download(
            file,
            cpr::Url{url},
            cpr::VerifySsl{false},
            cpr::ConnectTimeout{10s},
            cpr::LowSpeed{1024, 30},  // Abort if below 1 KiB/s for 30 seconds
            cpr::ProgressCallback{progress_wrapper}
        );
        file.close();

        if (cancelled) {
            spdlog::warn("Download of {} cancelled", url);
            fs::remove(temp_path, ec);
            return std::nullopt;
        }

        if (response.status_code != OK) {
            spdlog::warn(
                "Download attempt {}/{} for {} failed: {} ({})",
                attempt,
                MAX_RETRIES,
                url,
                response.status_code,
                response.error.message
            );
            continue;
        }

        if (!verify_file(temp_path, artifact)) {
            spdlog::warn(
                "Downloaded file failed verification (attempt {}/{})", attempt, MAX_RETRIES
            );
            fs::remove(temp_path, ec);
            continue;
        }

        fs::rename(temp_path, output_path, ec);
        if (ec) {
            spdlog::error(
                "Failed to move {} to {}: {}",
                temp_path.string(),
                output_path.string(),
                ec.message()
            );
            fs::remove(temp_path, ec);
            return std::nullopt;
        }

        spdlog::info("Downloaded and verified {} to {}", url, output_path.string());
        return downloaded;
    }

    fs::remove(temp_path, ec);
    spdlog::error("Failed to download {} after {} attempts", url, MAX_RETRIES);
    return std::nullopt;
}

}  // namespace xvc::update
