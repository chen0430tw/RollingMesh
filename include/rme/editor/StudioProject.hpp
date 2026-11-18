#pragma once
#include <string>
namespace rme::editor {
// Creates a new starter project; never replaces an existing project or scene.
void createStudioProject(const std::string &file, const std::string &character);
}
