#pragma once

#include <optional>
#include <string>

struct TrackerInfo {
    double duration=0;
    std::string format;
    std::string text;
};

// The helper process receives a verified local module as its standard input.
std::optional<TrackerInfo> read_tracker_info(int input);
