#include "stdafx.h"

#include <Utils/HttpCache.h>
#include <Utils/Json.h>
#include <Utils/TextUtils.h>

#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

namespace HttpCache {

struct IndexEntry {
    std::int64_t fetched = 0;
    std::int64_t lifetime = 0;
    std::string etag;
    std::string last_modified;
};

namespace {

namespace fs = std::filesystem;

constexpr std::chrono::seconds max_entry_age = std::chrono::hours(24 * 7);
constexpr const char* index_file_name = "http-index.json";

using Index = std::map<std::string, IndexEntry>;

std::mutex cache_mutex;

std::int64_t NowSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool IsFreshAt(const std::int64_t fetched, const std::int64_t lifetime, const std::int64_t now)
{
    return now >= fetched && now - fetched < lifetime;
}

std::string KeyOf(const std::string& url)
{
    return TextUtils::Sha256Hex(url.data(), url.size());
}

fs::path IndexPath(const fs::path& folder)
{
    return folder / index_file_name;
}

fs::path BodyPath(const fs::path& folder, const std::string& key)
{
    return folder / (key + ".body");
}

Index LoadIndex(const fs::path& folder)
{
    std::ifstream file(IndexPath(folder), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Index index;
    if (glz::read<SizeOptimisedJson{}>(index, text)) {
        return Index{};
    }
    return index;
}

void SaveIndex(const fs::path& folder, const Index& index)
{
    std::ofstream file(IndexPath(folder), std::ios::binary | std::ios::trunc);
    file << glz::write<SizeOptimisedJson{}>(index).value_or(std::string{});
}

void ParseValidators(const std::string& headers, std::string& etag, std::string& last_modified)
{
    std::istringstream lines(headers);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.starts_with("HTTP/")) {
            etag.clear();
            last_modified.clear();
            continue;
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string name = TextUtils::ToLower(line.substr(0, colon));
        const std::string value = TextUtils::trim(line.substr(colon + 1));
        if (name == "etag") {
            etag = value;
        }
        else if (name == "last-modified") {
            last_modified = value;
        }
    }
}

void DropExpired(const fs::path& folder, Index& index, const std::int64_t now)
{
    for (auto it = index.begin(); it != index.end();) {
        const bool validated = !it->second.etag.empty() || !it->second.last_modified.empty();
        const bool expired = !IsFreshAt(it->second.fetched, it->second.lifetime, now);
        const bool too_old = now - it->second.fetched > max_entry_age.count();
        if (too_old || (expired && !validated)) {
            std::error_code error;
            fs::remove(BodyPath(folder, it->first), error);
            it = index.erase(it);
        }
        else {
            ++it;
        }
    }
}

}

std::optional<Entry> Find(const fs::path& folder, const std::string& url)
{
    const std::string key = KeyOf(url);
    std::lock_guard lock(cache_mutex);
    const Index index = LoadIndex(folder);
    const auto indexed = index.find(key);
    if (indexed == index.end()) {
        return std::nullopt;
    }
    std::ifstream file(BodyPath(folder, key), std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    Entry entry;
    entry.body.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    entry.etag = indexed->second.etag;
    entry.last_modified = indexed->second.last_modified;
    entry.fetched = indexed->second.fetched;
    return entry;
}

bool IsFresh(const Entry& entry, const std::chrono::seconds lifetime)
{
    return IsFreshAt(entry.fetched, lifetime.count(), NowSeconds());
}

void Store(const fs::path& folder, const std::string& url, const std::string& body, const std::string& response_headers, const std::chrono::seconds lifetime)
{
    std::string etag;
    std::string last_modified;
    ParseValidators(response_headers, etag, last_modified);

    const std::string key = KeyOf(url);
    const auto now = NowSeconds();
    std::lock_guard lock(cache_mutex);
    std::error_code error;
    fs::create_directories(folder, error);
    {
        std::ofstream file(BodyPath(folder, key), std::ios::binary | std::ios::trunc);
        file.write(body.data(), static_cast<std::streamsize>(body.size()));
    }
    Index index = LoadIndex(folder);
    index[key] = IndexEntry{now, lifetime.count(), etag, last_modified};
    DropExpired(folder, index, now);
    SaveIndex(folder, index);
}

void Renew(const fs::path& folder, const std::string& url, const std::chrono::seconds lifetime)
{
    const std::string key = KeyOf(url);
    std::lock_guard lock(cache_mutex);
    Index index = LoadIndex(folder);
    const auto indexed = index.find(key);
    if (indexed == index.end()) {
        return;
    }
    indexed->second.fetched = NowSeconds();
    indexed->second.lifetime = lifetime.count();
    SaveIndex(folder, index);
}

}
