#pragma once

#include <string>

namespace PlaybookWindow {
    void Open(const std::string& file_name);
    void OpenNew(uint32_t map_id);
    void OnFileDeleted(const std::string& file_name);
    void Draw();
}
