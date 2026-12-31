#pragma once
#include <cstdint>
#include <string_view>

bool provides_library(std::string_view library);
uintptr_t resolve(std::string_view library, std::string_view symbol);
void list_exports();
