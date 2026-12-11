#pragma once
#include <cctype>
#include <optional>
#include <string>
#include <string_view>

// Extracts the user id from "/ws?user=<id>" ([A-Za-z0-9_-], 1 to 64 chars).
inline std::optional<std::string> parse_user(std::string_view target) {
    constexpr std::string_view prefix = "/ws?user=";
    if (target.substr(0, prefix.size()) != prefix) return std::nullopt;
    auto id = target.substr(prefix.size());
    if (id.empty() || id.size() > 64) return std::nullopt;
    for (unsigned char c : id)
        if (!std::isalnum(c) && c != '_' && c != '-') return std::nullopt;
    return std::string(id);
}
