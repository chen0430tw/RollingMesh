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

namespace Rme {
 // Importer plugins: a static class Rme.Importer with
 //   public static string Extensions()   e.g. ".nbt;.schem"
 //   public static void Import(string path)
 // hands meshes to the editor with Editor.AddMesh during Import.
 public static class Editor {
  // positions: x,y,z per vertex in metres (right-handed, Y up); triangles: three
  // indices each, counter-clockwise seen from outside. Returns the mesh number, or -1.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int AddMesh(string name,float[] positions,int[] triangles,float r,float g,float b,float a);
  // As AddMesh, plus optional per-vertex normals (x,y,z, pointing out) and texture
  // coordinates (u,v with v = 0 at the image top), and a base-colour image path.
  // Pass null for what the mesh lacks.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int AddTexturedMesh(string name,float[] positions,float[] normals,float[] uvs,int[] triangles,string texture,float r,float g,float b,float a);
  // A folder inside the project (created on demand) for files the import generates,
  // such as textures unpacked from an archive; null outside Import.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern string OutputFolder();
 }
 public static class SceneNative {
  // Queued until this update succeeds. Return 1 acknowledges a valid request;
  // file/device errors are reported by the host and do not undo scene commits.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int RequestSound(string path,float x,float y,float z,float volume);
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int ObjectCount();
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern ulong ObjectAt(int index);
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int TryGetPosition(ulong id,out float x,out float y,out float z);
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int TrySetPosition(ulong id,float x,float y,float z);
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int TryDestroy(ulong id);
  // The playable character's feet. 0 when nothing is playable.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int TryGetPlayer(out float x,out float y,out float z);
  // Puts the character there, standing still, once this update succeeds.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int TryMovePlayer(float x,float y,float z);
  // Text over the game, until replaced: a status panel in the top left corner and a banner
  // in the middle whose first line is large. Null or "" hides that part. Lines end with \n.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int ShowText(string status,string banner);
  // 0 forward, 1 back, 2 left, 3 right, 13 interact (Space: also jumps), 14 sprint; 0..1.
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern float ActionValue(int action);
  [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.InternalCall)] public static extern int Raycast(float ax,float ay,float az,float bx,float by,float bz,out ulong id,out float fraction);
 }
}
