using System;
namespace Rme {
 public static class GameScript {
  public static void Update(float time,float dt) {
   if(SceneNative.ObjectCount()!=1)throw new Exception("object enumeration");
   ulong id=SceneNative.ObjectAt(0);float x,y,z;
   if(SceneNative.TryGetPosition(id,out x,out y,out z)==0)throw new Exception("position query");
   if(SceneNative.TrySetPosition(id,x+1,y,z)==0)throw new Exception("position command");
   if(SceneNative.RequestSound("fixture.wav",1,2,3,.5f)==0)throw new Exception("sound request");
   if(SceneNative.TryGetPlayer(out x,out y,out z)==0||x!=7)throw new Exception("player query");
   if(SceneNative.TryMovePlayer(1,2,3)==0)throw new Exception("player move");
   if(SceneNative.TryMovePlayer(float.NaN,2,3)!=0)throw new Exception("invalid player move accepted");
   if(SceneNative.ShowText("状态 1",null)==0)throw new Exception("text");
   if(time>.5f)throw new Exception("intentional transaction rejection");
  }
 }
}
