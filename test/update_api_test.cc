#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>

#include "updater/cloud_metadata.h"
#include "updater/download_and_verify.h"
#include "updater/version.h"


namespace fs = std::filesystem;

using namespace xvc::update;


TEST(UpdateVersionTest, ParseVersionPlain)
{
    auto version = parse_version("1.2.3");
    ASSERT_TRUE(version.has_value());
    EXPECT_EQ(version->major, 1);
    EXPECT_EQ(version->minor, 2);
    EXPECT_EQ(version->patch, 3);
}

TEST(UpdateVersionTest, ParseVersionWithPrefix)
{
    auto lower = parse_version("v0.10.2");
    ASSERT_TRUE(lower.has_value());
    EXPECT_EQ(lower->major, 0);
    EXPECT_EQ(lower->minor, 10);
    EXPECT_EQ(lower->patch, 2);

    auto upper = parse_version("V3.0.7");
    ASSERT_TRUE(upper.has_value());
    EXPECT_EQ(upper->major, 3);
    EXPECT_EQ(upper->minor, 0);
    EXPECT_EQ(upper->patch, 7);
}

TEST(UpdateVersionTest, ParseVersionInvalid)
{
    EXPECT_FALSE(parse_version("").has_value());
    EXPECT_FALSE(parse_version("v").has_value());
    EXPECT_FALSE(parse_version("1.2").has_value());
    EXPECT_FALSE(parse_version("1.2.3.4").has_value());
    EXPECT_FALSE(parse_version("a.b.c").has_value());
    EXPECT_FALSE(parse_version("1.2.x").has_value());
    EXPECT_FALSE(parse_version("version 1.2.3 ").has_value());
}

TEST(UpdateVersionTest, ToStringRoundTrip)
{
    EXPECT_EQ(to_string(Version{1, 2, 3}), "1.2.3");
    EXPECT_EQ(to_string(Version{0, 0, 0}), "0.0.0");

    auto version = parse_version("v12.34.56");
    ASSERT_TRUE(version.has_value());
    EXPECT_EQ(to_string(*version), "12.34.56");
}

TEST(UpdateVersionTest, CompareVersions)
{
    EXPECT_EQ(compare_versions(Version{1, 2, 3}, Version{1, 2, 3}), 0);

    EXPECT_LT(compare_versions(Version{1, 2, 3}, Version{2, 0, 0}), 0);
    EXPECT_LT(compare_versions(Version{1, 2, 3}, Version{1, 3, 0}), 0);
    EXPECT_LT(compare_versions(Version{1, 2, 3}, Version{1, 2, 4}), 0);

    EXPECT_GT(compare_versions(Version{2, 0, 0}, Version{1, 9, 9}), 0);
    EXPECT_GT(compare_versions(Version{1, 3, 0}, Version{1, 2, 9}), 0);
    EXPECT_GT(compare_versions(Version{1, 2, 4}, Version{1, 2, 3}), 0);
}

TEST(UpdateVersionTest, IsNewerAndIsEqual)
{
    EXPECT_TRUE(is_newer(Version{1, 0, 1}, Version{1, 0, 0}));
    EXPECT_FALSE(is_newer(Version{1, 0, 0}, Version{1, 0, 0}));
    EXPECT_FALSE(is_newer(Version{0, 9, 9}, Version{1, 0, 0}));

    EXPECT_TRUE(is_equal(Version{1, 0, 0}, Version{1, 0, 0}));
    EXPECT_FALSE(is_equal(Version{1, 0, 1}, Version{1, 0, 0}));
}

namespace
{

constexpr auto VALID_VERSIONS_JSON = R"json({
    "updated_at": "2026-06-01T00:00:00Z",
    "latest_release": {
        "linux-x86_64": "0.2.0",
        "windows-x86_64": "v0.1.5"
    },
    "versions": [
        {
            "version": "0.2.0",
            "platform": "linux-x86_64",
            "environment": "release",
            "status": "stable",
            "released_at": "2026-05-30",
            "changelog": "Bug fixes",
            "download_base": "https://cdn.example.com/linux/0.2.0",
            "files": [
                {"name": "xvc-server-0.2.0.tar.xz", "size": 1024, "sha256": "abc123"},
                {"name": "xvc-server-0.2.0.yaml", "size": 64, "sha256": "def456"}
            ]
        },
        {
            "version": "0.1.0",
            "platform": "linux-x86_64",
            "environment": "release",
            "status": "deprecated",
            "deprecation_reason": "Security issue",
            "download_base": "https://cdn.example.com/linux/0.1.0",
            "files": [
                {"name": "xvc-server-0.1.0.tar.xz", "size": 512, "sha256": "aaa111"}
            ]
        },
        {
            "version": "0.1.5",
            "platform": "windows-x86_64",
            "environment": "dev",
            "download_base": "https://cdn.example.com/windows/dev/0.1.5",
            "files": []
        },
        {
            "version": "0.1.5",
            "platform": "windows-x86_64",
            "environment": "release",
            "download_base": "https://cdn.example.com/windows/0.1.5",
            "files": []
        }
    ]
})json";

}  // namespace

TEST(UpdateCloudMetadataTest, ParseVersionsJsonValid)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    EXPECT_EQ(matrix->updated_at, "2026-06-01T00:00:00Z");

    ASSERT_EQ(matrix->latest_release.size(), 2);
    EXPECT_TRUE(is_equal(matrix->latest_release.at("linux-x86_64"), Version{0, 2, 0}));
    EXPECT_TRUE(is_equal(matrix->latest_release.at("windows-x86_64"), Version{0, 1, 5}));

    ASSERT_EQ(matrix->versions.size(), 4);

    const auto &entry = matrix->versions.front();
    EXPECT_TRUE(is_equal(entry.version, Version{0, 2, 0}));
    EXPECT_EQ(entry.platform, "linux-x86_64");
    EXPECT_EQ(entry.environment, "release");
    EXPECT_EQ(entry.status, "stable");
    EXPECT_EQ(entry.released_at, "2026-05-30");
    EXPECT_EQ(entry.changelog, "Bug fixes");
    EXPECT_EQ(entry.download_base, "https://cdn.example.com/linux/0.2.0");
    ASSERT_EQ(entry.files.size(), 2);
    EXPECT_EQ(entry.files[0].name, "xvc-server-0.2.0.tar.xz");
    EXPECT_EQ(entry.files[0].size, 1024u);
    EXPECT_EQ(entry.files[0].sha256, "abc123");
}

TEST(UpdateCloudMetadataTest, ParseVersionsJsonDefaults)
{
    auto matrix = parse_version_matrix(R"json({
        "versions": [
            {"version": "1.0.0", "platform": "linux-x86_64"}
        ]
    })json");
    ASSERT_TRUE(matrix.has_value());
    ASSERT_EQ(matrix->versions.size(), 1);

    const auto &entry = matrix->versions.front();
    EXPECT_EQ(entry.environment, "release");
    EXPECT_EQ(entry.status, "stable");
    EXPECT_TRUE(entry.files.empty());
}

TEST(UpdateCloudMetadataTest, ParseVersionsJsonMalformed)
{
    EXPECT_FALSE(parse_version_matrix("not json at all").has_value());
    EXPECT_FALSE(parse_version_matrix("{\"versions\": [").has_value());
}

TEST(UpdateCloudMetadataTest, ParseVersionsJsonSkipsInvalidEntries)
{
    auto matrix = parse_version_matrix(R"json({
        "latest_release": {
            "linux-x86_64": "not-a-version",
            "windows-x86_64": 123,
            "macos-arm64": "2.0.0"
        },
        "versions": [
            {"version": "bogus", "platform": "linux-x86_64"},
            {"platform": "linux-x86_64"},
            {"version": "1.0.0"},
            {
                "version": "1.0.0",
                "platform": "linux-x86_64",
                "files": [
                    {"size": 10, "sha256": "abc"},
                    {"name": "kept.tar.xz", "size": 10, "sha256": "abc"}
                ]
            }
        ]
    })json");
    ASSERT_TRUE(matrix.has_value());

    // Invalid latest_release values are skipped, valid ones kept.
    ASSERT_EQ(matrix->latest_release.size(), 1);
    EXPECT_TRUE(is_equal(matrix->latest_release.at("macos-arm64"), Version{2, 0, 0}));

    // Entries without a valid version or platform are skipped; unnamed artifacts dropped.
    ASSERT_EQ(matrix->versions.size(), 1);
    ASSERT_EQ(matrix->versions.front().files.size(), 1);
    EXPECT_EQ(matrix->versions.front().files.front().name, "kept.tar.xz");
}

TEST(UpdateCloudMetadataTest, SelectLatestRelease)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    auto entry = select_latest_release(*matrix, "linux-x86_64");
    ASSERT_TRUE(entry.has_value());
    EXPECT_TRUE(is_equal(entry->version, Version{0, 2, 0}));
    EXPECT_EQ(entry->download_base, "https://cdn.example.com/linux/0.2.0");
}

TEST(UpdateCloudMetadataTest, SelectLatestReleaseUnknownPlatform)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    EXPECT_FALSE(select_latest_release(*matrix, "macos-arm64").has_value());
}

TEST(UpdateCloudMetadataTest, SelectLatestReleaseWithoutMatchingEntry)
{
    auto matrix = parse_version_matrix(R"json({
        "latest_release": {"linux-x86_64": "9.9.9"},
        "versions": [
            {"version": "1.0.0", "platform": "linux-x86_64"}
        ]
    })json");
    ASSERT_TRUE(matrix.has_value());

    EXPECT_FALSE(select_latest_release(*matrix, "linux-x86_64").has_value());
}

TEST(UpdateCloudMetadataTest, SelectExactRelease)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    auto entry = select_exact_release(*matrix, "linux-x86_64", Version{0, 2, 0});
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->platform, "linux-x86_64");
    EXPECT_TRUE(is_equal(entry->version, Version{0, 2, 0}));

    EXPECT_FALSE(select_exact_release(*matrix, "linux-x86_64", Version{9, 9, 9}).has_value());
}

TEST(UpdateCloudMetadataTest, SelectExactReleaseDeprecated)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    // Deprecated versions are skipped by default, but selectable when allowed.
    EXPECT_FALSE(select_exact_release(*matrix, "linux-x86_64", Version{0, 1, 0}).has_value());

    auto entry = select_exact_release(*matrix, "linux-x86_64", Version{0, 1, 0}, true);
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->status, "deprecated");
    EXPECT_EQ(entry->deprecation_reason, "Security issue");
}

TEST(UpdateCloudMetadataTest, SelectExactReleasePrefersReleaseEnvironment)
{
    auto matrix = parse_version_matrix(VALID_VERSIONS_JSON);
    ASSERT_TRUE(matrix.has_value());

    // 0.1.5 exists for windows in both "dev" (listed first) and "release".
    auto entry = select_exact_release(*matrix, "windows-x86_64", Version{0, 1, 5});
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->environment, "release");
    EXPECT_EQ(entry->download_base, "https://cdn.example.com/windows/0.1.5");
}

class UpdateVerifyFileTest : public testing::Test
{
protected:
    void SetUp() override
    {
        test_dir = fs::temp_directory_path() / "xvc_update_api_test";
        fs::create_directories(test_dir);

        test_file = test_dir / "artifact.bin";
        std::ofstream file(test_file, std::ios::binary);
        file << test_content;
    }

    void TearDown() override { fs::remove_all(test_dir); }

    // SHA256 of "Hello, World!"
    static constexpr auto test_content = "Hello, World!";
    static constexpr auto test_content_size = std::uint64_t{13};
    static constexpr auto test_content_hash =
        "dffd6021bb2bd5b0af676290809ec3a53191dd81c7f70a4b28688a362182986f";

    fs::path test_dir;
    fs::path test_file;
};

TEST_F(UpdateVerifyFileTest, CalculateSHA256)
{
    auto hash = calculate_sha256(test_file);
    ASSERT_TRUE(hash.has_value());
    EXPECT_EQ(*hash, test_content_hash);

    EXPECT_FALSE(calculate_sha256(test_dir / "missing.bin").has_value());
}

TEST_F(UpdateVerifyFileTest, VerifyFileValid)
{
    Artifact artifact{"artifact.bin", test_content_size, test_content_hash};
    EXPECT_TRUE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileHashIsCaseInsensitive)
{
    auto upper_hash = std::string(test_content_hash);
    for (auto &c : upper_hash) c = static_cast<char>(std::toupper(c));

    Artifact artifact{"artifact.bin", test_content_size, upper_hash};
    EXPECT_TRUE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileSizeMismatch)
{
    Artifact artifact{"artifact.bin", test_content_size + 1, test_content_hash};
    EXPECT_FALSE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileHashMismatch)
{
    Artifact artifact{
        "artifact.bin", test_content_size,
        "0000000000000000000000000000000000000000000000000000000000000000"
    };
    EXPECT_FALSE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileRejectsManifestWithoutSize)
{
    Artifact artifact{"artifact.bin", 0, test_content_hash};
    EXPECT_FALSE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileRejectsManifestWithoutHash)
{
    Artifact artifact{"artifact.bin", test_content_size, ""};
    EXPECT_FALSE(verify_file(test_file, artifact));
}

TEST_F(UpdateVerifyFileTest, VerifyFileMissingFile)
{
    Artifact artifact{"missing.bin", test_content_size, test_content_hash};
    EXPECT_FALSE(verify_file(test_dir / "missing.bin", artifact));
}
