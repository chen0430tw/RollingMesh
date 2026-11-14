#include "runtime_session.hpp"
#include "renderer_ao.hpp"
#include "rme/game/SaveGame.hpp"
#include "rme/audio/Audio.hpp"
namespace rmevk {
namespace {
constexpr int width=420,height=320;
std::array<HudFrame,kFramesInFlight> frames;
int selected=0,request=-1;
uint64_t revision=0,painted=UINT64_MAX;
rme::AudioSystem audio;
std::string status="ESC / TAB: resume    arrows / mouse: select";
const char* labels[]={"Resume","Save game  [F9]","Load game  [F10]","Export scene  [F6]","Toggle ambient occlusion","Quit"};
std::string pathFor(const char* name,const char* fallback) {const char* value=std::getenv(name);return value?value:fallback;}
void notify(const char* text) {status=text;++revision;std::printf("[session] %s\n",text);}
void activate(int action) {request=action;++revision;}
}
HudFrame& sessionUiFrame(int frame){return frames[frame];}
bool sessionUiKey(WPARAM key,LPARAM flags) {
    bool repeated=(flags&(1L<<30))!=0;
    if(key==VK_ESCAPE||key==VK_TAB) {
        if(!repeated){gMenuOpen=!gMenuOpen;++revision;}return true;
    }
    if(key==VK_F6||key==VK_F9||key==VK_F10) {
        if(!repeated)activate(key==VK_F6?3:key==VK_F9?1:2);return true;
    }
    if(!gMenuOpen)return false;
    if(!repeated) {
        if(key==VK_UP)selected=(selected+5)%6;
        if(key==VK_DOWN)selected=(selected+1)%6;
        if(key==VK_RETURN||key==VK_SPACE)activate(selected);
        ++revision;
    }
    return true;
}
bool sessionUiMouse(int x,int y,bool click) {
    if(!gMenuOpen)return false;
    int left=(int(gSwapExtent.width)-width)/2,top=(int(gSwapExtent.height)-height)/2;
    x-=left;y-=top;
    if(x>=20&&x<width-20&&y>=54&&y<54+6*34) {
        int item=(y-54)/34;
        if((y-54)%34<28) {
            if(item!=selected){selected=item;++revision;}
            if(click)activate(item);
        }
    }
    return true;
}
void createSessionAudio() {
    const char* enabled=std::getenv("RME_AUDIO");
    if(!enabled||std::strcmp(enabled,"0")!=0)audio.initialize(true);
}
void playGoalAudio(){audio.playSuccess();}
void processSessionRequests() {
    int action=request;request=-1;if(action<0)return;
    audio.playClick();
    if(action==0){gMenuOpen=false;return;}
    if(action==1) {
        rme::SaveGame state;state.scene=gScenePath;state.player=gPlayer;
        state.thirdPerson=gThirdPerson;state.won=gWin;state.animation=gGltfAnim;
        bool ok=rme::saveGame(pathFor("RME_SAVE_PATH","../out/player.rmesave"),state);
        notify(ok?"Game saved":"Save failed: destination must be writable");
    } else if(action==2) {
        rme::SaveGame state;
        if(!rme::loadGame(pathFor("RME_SAVE_PATH","../out/player.rmesave"),state))notify("Load failed: save missing or invalid");
        else if(state.scene!=gScenePath)notify("Load refused: save belongs to another scene");
        else {gPlayer=state.player;gThirdPerson=state.thirdPerson;gWin=state.won;
            if(gGltfAnimCount>0)gGltfAnim=state.animation%gGltfAnimCount;
            notify("Game loaded");}
    } else if(action==3) {
        bool ok=gHasSceneDocument&&rme::saveSceneDocument(pathFor("RME_SCENE_SAVE","../out/saved.rmscene"),gSceneDocument);
        notify(ok?"Scene exported to configured destination":"Scene export failed: no editable source or path");
    } else if(action==4) {gAoEnabled=!gAoEnabled;notify(gAoEnabled?"Ambient occlusion enabled":"Ambient occlusion disabled");}
    else if(action==5)gQuit=true;
}
void updateSessionUi(int frame) {
    if(!gMenuOpen)return;
    static rme::Image image(width,height,{.025f,.035f,.05f,.96f});
    static std::vector<uint8_t> rgba;
    if(painted!=revision) {
        image.clear({.025f,.035f,.05f,.96f});image.fillRect(0,0,width,3,{.25f,.7f,.9f,1});
        rme::drawText(image,20,18,"RME - PAUSED",{.9f,.96f,1,1},2);
        for(int i=0;i<6;++i) {
            bool active=i==selected;
            image.fillRect(20,54+i*34,width-40,28,active?rme::Color{.12f,.34f,.44f,1}:rme::Color{.07f,.10f,.14f,1});
            rme::drawText(image,32,64+i*34,labels[i],active?rme::Color{1,1,1,1}:rme::Color{.7f,.8f,.9f,1},1);
        }
        rme::drawText(image,16,282,status,{.55f,.75f,.85f,1},1);
        image.toRGBA8(rgba);painted=revision;
    }
    auto& f=frames[frame];
    for(int y=0;y<height;++y)std::memcpy(static_cast<uint8_t*>(f.mapped)+size_t(y)*f.rowPitch,rgba.data()+size_t(y)*width*4,size_t(width)*4);
}
void drawSessionUi(VkCommandBuffer cmd,int frame) {
    if(!gMenuOpen)return;
    float w=float(gSwapExtent.width),h=float(gSwapExtent.height);
    HudPush push{};push.ndcMin[0]=-float(width)/w;push.ndcMax[0]=float(width)/w;
    push.ndcMin[1]=-float(height)/h;push.ndcMax[1]=float(height)/h;
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,gHudPipeline);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,gHudPipeLayout,0,1,&frames[frame].descriptor,0,nullptr);
    vkCmdPushConstants(cmd,gHudPipeLayout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(push),&push);
    vkCmdDraw(cmd,6,1,0,0);
}
void destroySessionUi() {
    audio.shutdown();
    for(auto& frame:frames) {
        if(frame.mapped)vkUnmapMemory(gDevice,frame.memory);
        if(frame.view)vkDestroyImageView(gDevice,frame.view,nullptr);
        if(frame.image)vkDestroyImage(gDevice,frame.image,nullptr);
        if(frame.memory)vkFreeMemory(gDevice,frame.memory,nullptr);
        frame={};
    }
}
}
