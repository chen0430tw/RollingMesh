#include "rme/editor/StudioProject.hpp"
#include "rme/editor/ProjectDocument.hpp"
#include "rme/io/AtomicFile.hpp"
#include <stdexcept>
namespace rme::editor {
void createStudioProject(const std::string &file, const std::string &character) {
    namespace fs=std::filesystem;
    const auto path=fs::absolute(fromUtf8(file)).lexically_normal();
    if(!projectFilename(file)||fs::exists(path))throw std::invalid_argument("请选择一个新的 .rmeproj 或 .raeproj 文件名");
    const auto scene=path.parent_path()/"Scenes"/(path.stem().wstring()+L".rmscene");
    if(fs::exists(scene))throw std::invalid_argument("同名初始场景已存在，请选择其他项目名");
    if(!fs::is_regular_file(fromUtf8(character)))throw std::runtime_error("初始角色不存在，请先构建 rme_sample_game");
    ProjectDocument doc;doc.root=utf8(path.parent_path());doc.scene=utf8(scene);doc.character=character;
    doc.camera.target={0,1,0};doc.camera.distance=10;doc.camera.pitch=.43633232f;doc.camera.yaw=.61086524f;doc.validate();
    Project project(doc.root);
    for(auto directory:{"Scripts","Audio","Builds"})fs::create_directories(path.parent_path()/directory);
    if(!writeTextAtomically(doc.scene,"floor 0\nspawn 0 0\nbox 0 -.1 0 12 .1 12 .22 .25 .3\n"))throw std::runtime_error("无法初始化项目场景");
    project.import(character);saveProject(utf8(path),doc);
}
}
