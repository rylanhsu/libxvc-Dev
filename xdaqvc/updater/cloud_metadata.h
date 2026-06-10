struct Artifact {
    std::string name,
    std::uint64_t size = 0,
    std::string sha256 = "",
};

// This name not good
struct VersionEntry {
    Version version,
    std::string platform,
    std::string environment,  // release or dev
    std::string status,  // stable or deprecated
    std::string release_date,
    std::string changelog,
    std::string deprecation_reason,
    std::string download_base,
    std::vector<Artifact> artifacts;
};

struct VersionMatrix {
    std::string update_date,
    std::map<std::string, Version> latest_release;
    std::vector<VersionEntry> versions,
};

std::optional<VersionMatirx> parse_versions_json(std::string_view json_text);

// Why this url not be a const into function
std::optional<VersionMatrix> fetch_versions_json(const std::string& cloud_base_url)

std::optional<VersionEntry> select_latest_release(
    const VersionMatrix& versionMatrix,
    const std::string& platform);

std::optional<VersionEntry> select_exact_release(
    const VersionMatrix& versionMatrix,
    const std::string& platform,
    const Version& version,
    bool allow_deprecated = false,
);

