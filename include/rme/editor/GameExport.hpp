#pragma once
#include <filesystem>
#include <string>
#include "rme/editor/ProjectDocument.hpp"
namespace rme::exporting {
struct Options {
    std::string target="windows",name="Game",endpoint="127.0.0.1:7777";
    std::filesystem::path output,build,source,mono;
    bool archive=false;
};
std::string blocker(const std::string&target);
// Produces a new directory, preserving original scenes/assets and existing exports.
// Throws before publishing the directory if a dependency cannot be resolved.
void game(const editor::ProjectDocument&,const Options&);
}
