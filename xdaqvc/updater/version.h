#pragma once

#include <optional>
#include <string>
#include <string_view>


namespace xvc::update
{

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

// Accepts "X.Y.Z" and "vX.Y.Z" (normalized to "X.Y.Z").
std::optional<Version> parse_version(std::string_view text);

std::string to_string(const Version &version);

// Returns < 0 if lhs < rhs, 0 if equal, > 0 if lhs > rhs.
int compare_version(const Version &lhs, const Version &rhs);

bool is_newer(const Version &current, const Version &candidate);
bool is_equal(const Version &current, const Version &candidate);

}  // namespace xvc::update
