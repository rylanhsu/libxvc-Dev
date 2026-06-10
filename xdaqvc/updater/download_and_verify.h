struct DownloadedArtifact {
    Artifact artifact,
    std::filesystem::path path,
    std::string url,
};

std::optional<std::string> caculate_sha256(const std::filesystem::path& path);

bool verify_file(const std::filesystem::path& path, const Artifact& artifact);

using ProcessCallback = std::function<bool(std::uint64_t done, std::uint64_t total)>

std::optional<DownloadedArtifact> download_artifact(
    const std::string& cloud_base_url,
    const VersionEntry& version_entryy,
    const Artifact& artifact,
    const std::filesystem::path& download_dir,
    ProgressCallback progress = nullptr,
);
