#pragma once
#include <string>
namespace rme {
// Write to a unique sibling temporary file, then replace the destination.
// Failure before replacement leaves the previous destination intact.
bool writeTextAtomically(const std::string& path,const std::string& text);
}
