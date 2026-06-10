struct Version {
    int major = 0,
    int minor = 0,
    int patch = 0,
};

std::optional<Version> parse_version(std::string_view text);
std::string to_string(const Version& version);
int compare_versions(const Version& lhs, const Version& rhs);
bool is_newer_version(const Version& current, const Version& candidate);
bool is_equal(const Version& current, const Version& candidate);
