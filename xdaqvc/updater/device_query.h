struct DeviceEndpoint {
    std::string host,
    int server_post = 8000,
    int update_port = 8001,
}

std::optional<Version> get_device_version(const DeviceEndpoint& dev_ep);

