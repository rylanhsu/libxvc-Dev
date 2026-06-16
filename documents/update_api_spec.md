# libxvc Update API Design

## Abstract

libxvc needs a small updater API that lets C++ programs:

1. Parse and compare SemVer versions.
2. Fetch and parse Kontex Cloud `versions.json`.
3. Select the latest stable release for a platform, or select an exact version when forced.
4. Read the current device version from the device server.
5. Download the update artifact into a local temp/download directory.
6. Verify the downloaded file with SHA-256 and size from `versions.json`.
7. Transfer the verified package to the device update service.
8. Stream device update logs while the update is being applied.

The API should replace the old cloud flow that lists bucket directories and downloads YAML metadata. New clients must consume only `<cloud_base_url>/versions.json`.

## Required C++ API

### Version

```cpp
namespace xvc::update {

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

std::optional<Version> parse_version(std::string_view text);
std::string to_string(const Version& version);
int compare_versions(const Version& lhs, const Version& rhs);
bool is_newer(const Version& candidate, const Version& current);
bool is_equal(const Version& candidate, const Version& current);

}
```

Rules:

- Accept `X.Y.Z`.
- Optionally accept `vX.Y.Z` at public API boundaries and normalize to `X.Y.Z`.
- Compare by `major`, then `minor`, then `patch`.

### Cloud Metadata

```cpp
namespace xvc::update {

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
std::optional<VersionMatrix> fetch_versions_json(const std::string& cloud_base_url);

std::optional<VersionEntry> select_latest_release(
    const VersionMatrix& matrix,
    const std::string& platform
);

std::optional<VersionEntry> select_exact_release(
    const VersionMatrix& matrix,
    const std::string& platform,
    const Version& version,
    bool allow_deprecated = false
);

}
```

Rules:

- `fetch_versions_json()` performs `GET <cloud_base_url>/versions.json`.
- `latest_release[platform]` is the source of truth for automatic stable updates.
- If `latest_release` has no key for the current platform, no automatic update is available.
- Clients must not list `dist/` or `dev/` folders.
- Each platform version is expected to have exactly one artifact in `files`.
- `download_base` plus `files[0].name` creates the artifact URL.

### Device Query

```cpp
namespace xvc::update {

struct DeviceEndpoint {
    std::string host;
    int server_port = 8000;
    int update_port = 8001;
};

std::optional<Version> get_device_version(const DeviceEndpoint& device);

}
```

This wraps the existing device server endpoint:

- `GET http://<host>:<server_port>/api_version`

The API returns this as `device_version`. The HTTP endpoint name stays `/api_version` for compatibility, but updater callers should treat the returned value as the single source device version.

### Download and Verify

```cpp
namespace xvc::update {

struct DownloadedArtifact {
    Artifact artifact;
    std::filesystem::path path;
    std::string url;
};

using ProgressCallback = std::function<bool(std::uint64_t done, std::uint64_t total)>;

std::optional<std::string> calculate_sha256(const std::filesystem::path& path);

bool verify_file(
    const std::filesystem::path& path,
    const Artifact& artifact
);

std::optional<DownloadedArtifact> download_artifact(
    const VersionEntry& entry,
    const Artifact& artifact,
    const std::filesystem::path& download_dir,
    ProgressCallback progress = nullptr
);

}
```

Rules:

- Each selected `VersionEntry` must contain exactly one artifact.
- Download to a temp file first, then rename after verification.
- Verify manifest `size` and `sha256`. The manifest `size` is mandatory; reject the
  artifact if `size` is `0` or absent, since the current device YAML path no longer
  carries size and the new `versions.json` flow must restore this check.
- The artifact URL is `entry.download_base` + `artifact.name`.
- Delete incomplete temp files on failure or cancellation.
- Reuse an existing local file only if verification succeeds.

### Device Transfer

```cpp
namespace xvc::update {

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

using LogCallback = std::function<void(const LogEntry&)>;

std::optional<Handshake> perform_handshake(const DeviceEndpoint& device);

std::optional<PreparedTransfer> prepare_transfer(
    const DeviceEndpoint& device,
    const Handshake& handshake,
    const DownloadedArtifact& artifact
);

bool transfer_file_and_apply_update(
    const DeviceEndpoint& device,
    const Handshake& handshake,
    const PreparedTransfer& transfer,
    const DownloadedArtifact& artifact,
    ProgressCallback progress = nullptr
);

std::thread stream_update_logs(
    const DeviceEndpoint& device,
    const Handshake& handshake,
    const PreparedTransfer& transfer,
    LogCallback on_log
);

}
```

This wraps the existing update service endpoints:

- `GET /handshake`
- `POST /prepare-transfer`
- `POST /transfer/<transfer_id>`
- `GET /stream-logs/<transfer_id>`

## Migration Notes

- Replace `get_version_table()` with `fetch_versions_json()` and `parse_version_matrix()`.
- Replace remote directory listing and YAML metadata parsing in the update path.
- Keep the existing SHA-256, device version, handshake, transfer, and log-streaming implementations as lower-level building blocks.
- The new API lives in `namespace xvc::update`. It redefines `Version` and `LogEntry`,
  which already exist in `namespace xvc`. To avoid collisions, the new types are the
  source of truth going forward; the legacy `xvc::Version` and `xvc::LogEntry` should be
  removed once callers migrate, or aliased to the `xvc::update` types during the
  transition. Do not leave two independent definitions in scope.

