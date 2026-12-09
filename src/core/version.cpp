// Version string of the build (ULANA_VERSION comes from project(VERSION) in CMakeLists.txt).
#include "core/version.hpp"

namespace ulana {
std::string_view version() { return ULANA_VERSION; }
}  // namespace ulana
