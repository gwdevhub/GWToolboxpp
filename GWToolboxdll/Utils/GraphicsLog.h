#pragma once

#include <deque>
#include <mutex>
#include <string>

class GraphicsLog {
public:
    explicit GraphicsLog(const char* name)
        : name(name) {}

    void Add(const char* format, ...);
    bool Check(HRESULT result, const char* format, ...);
    void AddDeviceSummary(IDirect3DDevice9* device, const char* event);
    [[nodiscard]] bool HasErrors();
    [[nodiscard]] std::string GetText();
    void Draw(const char* title);

private:
    struct Entry {
        std::string key, line;
    };

    void Append(const std::string& key, const std::string& message, bool once);

    const char* name;
    std::deque<Entry> entries;
    std::mutex entries_mutex;
    bool has_errors = false;
};
