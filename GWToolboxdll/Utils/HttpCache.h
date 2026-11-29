#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace HttpCache {

struct Entry {
    std::string body;
    std::string etag;
    std::string last_modified;
    std::int64_t fetched = 0;
};

std::optional<Entry> Find(const std::filesystem::path& folder, const std::string& url);
bool IsFresh(const Entry& entry, std::chrono::seconds lifetime);
void Store(const std::filesystem::path& folder, const std::string& url, const std::string& body, const std::string& response_headers, std::chrono::seconds lifetime);
void Renew(const std::filesystem::path& folder, const std::string& url, std::chrono::seconds lifetime);

}
