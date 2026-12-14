#pragma once

#include <string>

int RunLauncher(std::string startup_error = {});

int InjectQuietly(bool replace);
