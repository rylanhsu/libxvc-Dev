#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "cloud_metadata.h"


namespace xvc::update
{

struct DownloadedArtifact {
    Artifact artifact;
    std::filesystem::path path;
    std::string url;
};

// Return false to cancel the transfer.
using ProgressCallback = std::function<bool(std::uint64_t done, std::uint64_t total)>;

std::optional<std::string> calculate_sha256(const std::filesystem::path &path);

// Checks the file against the manifest size and SHA-256. The manifest size is
// mandatory; an artifact with size 0 is rejected.
bool verify_file(const std::filesystem::path &path, const Artifact &artifact);

// Downloads <entry.download_base>/<artifact.name> into download_dir, verifying
// against the manifest. An existing local file is reused only if it verifies.
std::optional<DownloadedArtifact> download_artifact(
    const VersionEntry &entry, const Artifact &artifact, const std::filesystem::path &download_dir,
    ProgressCallback progress = nullptr
);

}  // namespace xvc::update
