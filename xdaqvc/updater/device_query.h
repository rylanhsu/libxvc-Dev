#pragma once

#include <optional>
#include <string>

#include "version.h"


namespace xvc::update
{

struct DeviceEndpoint {
    std::string host;
    int server_port = 8000;
    int update_port = 8001;
};

// Reads the current device version from GET http://<host>:<server_port>/api_version.
std::optional<Version> get_device_version(const DeviceEndpoint &device);

}  // namespace xvc::update
