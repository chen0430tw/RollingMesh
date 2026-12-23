using System;
using System.IO;
using System.Text;
namespace Rme {
 // 星屿拾光: collect every light crystal on the floating isles, dodge the patrol drones,
 // then leave through the star gate. Object numbers come from build_game.py.
 public static class GameScript {
  const ulong Crystal=101,Drone=201,Fence=301;
  const int Drones=4,Lives=3;
  const float Limit=120,SpawnX=0,SpawnY=.05f,SpawnZ=11,GateX=0,GateZ=-20;
  enum State{Ready,Playing,Won,Lost}
  static State state=State.Ready;
  static int crystals,taken,lives;
  static bool[] got;
  static float[] homeX,homeY,homeZ;
  static float fenceX,fenceY,fenceZ,clock,safe,note,ended,droneTime,startX,startZ;
  static bool interact;
  static string message="";
  static readonly string audio=Path.Combine(Path.GetDirectoryName(typeof(GameScript).Assembly.Location),"..","Audio");

  static void Play(string name,float volume){
   float x,y,z;if(SceneNative.TryGetPlayer(out x,out y,out z)!=0)SceneNative.RequestSound(Path.GetFullPath(Path.Combine(audio,name)),x,y+1,z,volume);
  }
  static void Setup(){
   float x,y,z;while(SceneNative.TryGetPosition(Crystal+(ulong)crystals,out x,out y,out z)!=0)crystals++;
   got=new bool[crystals];homeX=new float[crystals];homeY=new float[crystals];homeZ=new float[crystals];
   for(int i=0;i<crystals;i++)SceneNative.TryGetPosition(Crystal+(ulong)i,out homeX[i],out homeY[i],out homeZ[i]);
   SceneNative.TryGetPosition(Fence,out fenceX,out fenceY,out fenceZ);
   SceneNative.TryGetPlayer(out startX,out y,out startZ);
   Reset();
  }
  static void Reset(){
   for(int i=0;i<crystals;i++){if(got[i])SceneNative.TrySetPosition(Crystal+(ulong)i,homeX[i],homeY[i],homeZ[i]);got[i]=false;}
   SceneNative.TrySetPosition(Fence,fenceX,fenceY,fenceZ);
   taken=0;lives=Lives;clock=Limit;safe=0;note=0;message="";
  }
  static void Respawn(){SceneNative.TryMovePlayer(SpawnX,SpawnY,SpawnZ);safe=2;}
  static void End(State result,string sound){
   state=result;ended=0;Play(sound,.8f);
   Native.Log((result==State.Won?"won":"lost")+" crystals="+taken+" lives="+lives+" left="+clock.ToString("0.0"));
  }
  static void Hurt(string why){
   lives--;Play("hit.wav",.8f);Native.Log("hurt lives="+lives);
   Respawn();
   if(lives<=0){End(State.Lost,"lose.wav");return;}
   message=why;note=2;
  }
  // Four patrols: two sweep the main isle, one circles the west isle, one guards the gate.
  static void DroneAt(int i,float t,out float x,out float z){
   switch(i){
    case 0:x=(float)Math.Sin(t*.75f)*5.6f;z=-2.6f;break;
    case 1:x=(float)Math.Sin(t*.9f+2)*5.6f;z=-7.2f;break;
    case 2:x=-12+(float)Math.Cos(t*1.1f)*1.2f;z=-5+(float)Math.Sin(t*1.1f)*1.2f;break;
    default:x=(float)Math.Sin(t*.8f)*3.2f;z=-17.2f;break;
   }
  }
  static void MoveDrones(float dt){
   droneTime+=dt;
   for(int i=0;i<Drones;i++){float x,z;DroneAt(i,droneTime,out x,out z);SceneNative.TrySetPosition(Drone+(ulong)i,x,.65f+.12f*(float)Math.Sin(droneTime*3+i),z);}
  }
  static string Stars(){return clock>Limit*.55f&&lives==Lives?"★ ★ ★":clock>Limit*.3f?"★ ★ ☆":"★ ☆ ☆";}
  static void Hud(){
   var s=new StringBuilder();
   s.Append("光晶  ").Append(taken).Append(" / ").Append(crystals).Append("\n生命  ");
   for(int i=0;i<Lives;i++)s.Append(i<lives?"♥ ":"♡ ");
   int seconds=(int)Math.Ceiling(clock);s.Append("\n时间  ").Append(seconds/60).Append(':').Append((seconds%60).ToString("00"));
   string banner=null;
   if(state==State.Ready)banner="星屿拾光\n收集全部光晶，打开星门\nWASD 移动 · Shift 奔跑 · 空格 跳跃 · 拖动鼠标转视角";
   else if(state==State.Won)banner="回家了！\n"+Stars()+"\n用时 "+(Limit-clock).ToString("0.0")+" 秒，剩余生命 "+lives+"\n按空格再玩一次";
   else if(state==State.Lost)banner=(clock<=0?"天亮了……":"能量耗尽")+"\n收集了 "+taken+" / "+crystals+" 颗光晶\n按空格重新开始";
   else if(note>0)banner=message;
   SceneNative.ShowText(s.ToString(),banner);
  }
  public static void Update(float time,float dt){
   if(got==null)Setup();
   bool down=SceneNative.ActionValue(13)>.5f,pressed=down&&!interact;interact=down;
   float x,y,z;if(SceneNative.TryGetPlayer(out x,out y,out z)==0)return;
   MoveDrones(dt);Step(x,y,z,dt,pressed);Hud();
  }
  static void Step(float x,float y,float z,float dt,bool pressed){
   if(state==State.Ready){
    float mx=x-startX,mz=z-startZ;if(mx*mx+mz*mz>.04f||pressed){state=State.Playing;Native.Log("start crystals="+crystals);}
    return;
   }
   if(state!=State.Playing){
    ended+=dt;if(y<-5)Respawn();
    if(ended>1&&pressed){Reset();Respawn();state=State.Playing;Native.Log("restart");}
    return;
   }
   clock=Math.Max(0,clock-dt);safe=Math.Max(0,safe-dt);note=Math.Max(0,note-dt);
   if(clock<=0){End(State.Lost,"lose.wav");return;}
   if(y<-5){Hurt("掉下去了！小心边缘");return;}
   for(int i=0;i<crystals;i++){
    if(got[i])continue;float dx=x-homeX[i],dz=z-homeZ[i],dy=y+.45f-homeY[i];
    if(dx*dx+dz*dz>1.1f*1.1f||Math.Abs(dy)>1.1f)continue;
    got[i]=true;taken++;SceneNative.TrySetPosition(Crystal+(ulong)i,homeX[i],-60,homeZ[i]);Play("pickup.wav",.7f);Native.Log("crystal "+taken);
    if(taken==crystals){SceneNative.TrySetPosition(Fence,fenceX,-60,fenceZ);Play("gate.wav",.8f);message="星门已打开\n往北过桥，走进光环";note=3.5f;Native.Log("gate open");}
   }
   if(safe<=0)for(int i=0;i<Drones;i++){
    float ox,oz;DroneAt(i,droneTime,out ox,out oz);
    if((x-ox)*(x-ox)+(z-oz)*(z-oz)<1.02f&&y<1.6f){Hurt("被无人机撞到了！");return;}
   }
   if(taken==crystals&&(x-GateX)*(x-GateX)+(z-GateZ)*(z-GateZ)<1.0f)End(State.Won,"win.wav");
  }
 }
}
