#pragma once
#include "rme/input/Input.hpp"
#include <vector>
#include <istream>
#include <sstream>
#include <string>
namespace rme {
class ActionMap {
    std::array<std::vector<int>, size_t(Key::Count)> buttons_{};
public:
    inline static constexpr const char* names[]={"Forward","Back","StrafeLeft","StrafeRight","Up","Down","LookLeft","LookRight","LookUp","LookDown","ToggleFly","ToggleView","NextAnimation","Interact","Sprint","Pause","SaveGame","LoadGame","Quit"};
    void bind(Key action,int button) { buttons_[size_t(action)].push_back(button); }
    // Transactional config load. Each action's entries replace its defaults.
    // Format: action-name integer-button-code (platform defines button codes).
    bool load(std::istream& stream) {
        auto candidate=*this;
        std::array<bool,size_t(Key::Count)> seen{};
        std::string line;
        while(std::getline(stream,line)) {
            if(auto hash=line.find('#');hash!=std::string::npos) line.erase(hash);
            std::istringstream row(line);std::string name,extra;int code=0;
            if(!(row>>name)) continue;
            if(!(row>>code) || row>>extra || code<0 || code>255) return false;
            size_t i=0;while(i<size_t(Key::Count) && name!=names[i]) ++i;
            if(i==size_t(Key::Count)) return false;
            if(!seen[i]) { candidate.buttons_[i].clear();seen[i]=true; }
            candidate.buttons_[i].push_back(code);
        }
        *this=candidate;return true;
    }
    template<class Query> InputState sample(Query isDown) const {
        InputState out;
        for(size_t i=0;i<buttons_.size();++i)
            for(int code:buttons_[i]) if(isDown(code)) { out.set(Key(i),true);break; }
        return out;
    }
};
} // namespace rme
