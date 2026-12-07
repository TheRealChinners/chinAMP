#pragma once

#include <optional>
#include <string>

inline constexpr int max_tracker_channels=192;
inline constexpr int max_scope_channels=32;
inline constexpr int scope_sample_rate=12000;

struct TrackerInfo {
    int channels=0;
    double duration=0;
    std::string format;
    std::string text;
};

// The helper process receives a verified local module as its standard input.
std::optional<TrackerInfo> read_tracker_info(int input);

// Render the first tracker channels in isolation as interleaved float PCM.
bool render_tracker_scopes(int input,int count,double start);
