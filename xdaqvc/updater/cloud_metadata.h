#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "version.h"


namespace xvc::update
{

struct Artifact {
    std::string name;
    std::uint64_t size = 0;
    std::string sha256;
};

struct VersionEntry {
    Version version;
    std::string platform;
    std::string environment;  // "release" or "dev"
    std::string status;       // "stable" or "deprecated"
    std::string released_at;
    std::string changelog;
    std::string deprecation_reason;
    std::string download_base;
    std::vector<Artifact> files;
};

struct VersionMatrix {
    std::string updated_at;
    std::map<std::string, Version> latest_release;
    std::vector<VersionEntry> versions;
};

std::optional<VersionMatrix> parse_version_matrix(std::string_view json_text);

// Performs GET <cloud_base_url>/versions.json and parses it.
std::optional<VersionMatrix> fetch_versions_json(const std::string &cloud_base_url);

// Resolves matrix.latest_release[platform] to its full version entry.
// Returns std::nullopt when no automatic update is available for the platform.
std::optional<VersionEntry> select_latest_release(
    const VersionMatrix &matrix, const std::string &platform
);

std::optional<VersionEntry> select_exact_release(
    const VersionMatrix &matrix, const std::string &platform, const Version &version,
    bool allow_deprecated = false
);

}  // namespace xvc::update
