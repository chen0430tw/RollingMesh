using System;
using System.Runtime.CompilerServices;
namespace Rme {
 public static class Native {
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int BoneCount();
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int MorphCount();
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int FindBone(string name);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int FindMorph(string name);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern string BoneName(int index);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern string MorphName(int index);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern void Log(string message);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int TrySetBoneRotation(int bone,float x,float y,float z,float w);
  [MethodImpl(MethodImplOptions.InternalCall)] public static extern int TrySetMorph(int morph,float weight);
  public static void RotateZ(int bone,float degrees) {
   double half=degrees*Math.PI/360.0;
   if(TrySetBoneRotation(bone,0,0,(float)Math.Sin(half),(float)Math.Cos(half))==0)
    throw new ArgumentException("Invalid bone index or rotation");
  }
  public static void SetMorph(int morph,float value) {
   if(TrySetMorph(morph,value)==0)throw new ArgumentException("Invalid morph index or weight (0..1)");
  }
 }
}
