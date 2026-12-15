#pragma once

#include <vector>

#include <GWCA/Constants/Constants.h>

namespace ProfessionPicker {
    bool MultiSelect(const char* label, std::vector<GW::Constants::Profession>& selected, const char* empty_preview);
}
