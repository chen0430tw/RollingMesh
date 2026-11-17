using System;
using System.Runtime.CompilerServices;
namespace Rme {
 public static class RigScript {
  public static void Update(float time,float dt) {
   int bone=Native.FindBone("頭"); // Gene and many Japanese PMX rigs use this name.
   if(bone<0) bone=0;
   float angle=(float)Math.Sin(time)*0.4f;
   if(Native.TrySetBoneRotation(bone,0,0,(float)Math.Sin(angle/2),(float)Math.Cos(angle/2))==0)
    throw new InvalidOperationException("invalid bone rotation");
   if(Native.MorphCount()>0) Native.TrySetMorph(0,0.5f+0.5f*(float)Math.Sin(time));
  }
 }
 public static class BridgeTest {
  public static void Update(float time,float dt) {
   if(Native.BoneCount()<1 || Native.TrySetBoneRotation(-1,0,0,0,1)!=0 || Native.TrySetBoneRotation(0,float.NaN,0,0,1)!=0 || Native.TrySetBoneRotation(0,0,0,0,0)!=0 || Native.TrySetMorph(0,float.NaN)!=0)
    throw new Exception("native validation failed");
   Native.TrySetBoneRotation(0,0,0,0.70710678f,0.70710678f);
   if(Native.MorphCount()>0)Native.TrySetMorph(0,0.25f);
   if(time<0)throw new InvalidOperationException("transaction rollback test");
  }
 }
 public static class BadEntry { public static void Update(int time,int dt){} }
}
