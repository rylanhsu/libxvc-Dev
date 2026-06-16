#include "version.h"

#include <fmt/format.h>

#include <regex>


namespace xvc::update
{

std::optional<Version> parse_version(std::string_view text)
{
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
        text.remove_prefix(1);
    }

    static const std::regex version_regex(R"((\d+)\.(\d+)\.(\d+))");
    std::cmatch matches;
    if (!std::regex_match(text.data(), text.data() + text.size(), matches, version_regex)) {
        return std::nullopt;
    }

    try {
        return Version{
            std::stoi(matches[1].str()), std::stoi(matches[2].str()), std::stoi(matches[3].str())
        };
    } catch (...) {
        return std::nullopt;
    }
}

std::string to_string(const Version &version)
{
    return fmt::format("{}.{}.{}", version.major, version.minor, version.patch);
}

bool is_newer(const Version &current, const Version &candidate)
{
    return compare_versions(current, candidate) < 0;
}

bool is_equal(const Version &current, const Version &candidate)
{
    return compare_versions(current, candidate) == 0;
}

int compare_versions(const Version &lhs, const Version &rhs)
{
    if (lhs.major != rhs.major) return lhs.major < rhs.major ? -1 : 1;
    if (lhs.minor != rhs.minor) return lhs.minor < rhs.minor ? -1 : 1;
    if (lhs.patch != rhs.patch) return lhs.patch < rhs.patch ? -1 : 1;
    return 0;
}

}  // namespace xvc::update