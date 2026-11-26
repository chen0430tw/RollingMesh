// GTA IV importer plugin for RollingMesh Engine.
// Reads two kinds of files:
//  * OpenIV openFormats text drawables: .odr (shaders + LOD group) and the .mesh files
//    they list, or a single .mesh.
//  * Native RSC5 resources from the PC game: .wft (fragment, e.g. vehicles), .wdr
//    (drawable) and .wdd (drawable dictionary), with textures from .wtd dictionaries in
//    the same folder (class Rsc below).
//
// There is no published specification; the openFormats layout follows community converters:
//   .odr  Shaders { <name>.sps { DiffuseSampler <texture> ... } ... }
//         LodGroup { High <distance> { <path>.mesh <n> } Med ... }
//   .mesh Geometry { ShaderIndex <i> ... Indices <n> { i i i ... } Vertices <n> { line per vertex } }
// A vertex line holds fields separated by " / ": the position first, then (by shader)
// blend weights and indices (4 values each), the normal (3), colour (4), texture
// coordinates (2) and tangent. Positions are RAGE Z-up and become Y-up here.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;

namespace Rme {
public static class Importer {
  public static string Extensions() { return ".odr;.mesh;.wft;.wdr;.wdd"; }

  public static void Import(string path) {
    var ext = Path.GetExtension(path).ToLowerInvariant();
    if (ext == ".wft" || ext == ".wdr" || ext == ".wdd") { Rsc.Import(path); return; }
    var folder = Path.GetDirectoryName(Path.GetFullPath(path));
    var shaders = new List<string>();
    var meshes = new List<string>();
    if (path.EndsWith(".odr", StringComparison.OrdinalIgnoreCase)) {
      ReadOdr(File.ReadAllLines(path), shaders, meshes);
      if (meshes.Count == 0) throw new InvalidDataException("no .mesh listed in the LodGroup of " + Path.GetFileName(path));
    } else meshes.Add(path);
    int parts = 0;
    foreach (var mesh in meshes) {
      var file = Path.IsPathRooted(mesh) ? mesh : Path.Combine(folder, mesh.Replace('\\', Path.DirectorySeparatorChar));
      if (!File.Exists(file)) throw new FileNotFoundException("mesh not found: " + mesh);
      parts += ReadMesh(file, shaders, folder);
    }
    Native.Log("GTA IV openFormats " + Path.GetFileName(path) + ": " + meshes.Count + " mesh file(s), " + parts + " geometry part(s)");
  }

  // ---- .odr: shader textures and the highest level of detail ----
  static void ReadOdr(string[] lines, List<string> shaders, List<string> meshes) {
    // Blocks are found by name at any depth (files usually wrap everything in braces).
    string section = null, lod = null;
    int depth = 0, sectionDepth = 0;
    foreach (var raw in lines) {
      var line = raw.Trim();
      if (line.Length == 0) continue;
      if (line == "{") { ++depth; continue; }
      if (line == "}") {
        --depth;
        if (section != null && depth <= sectionDepth) section = null;
        if (depth <= sectionDepth + 1) lod = null;
        continue;
      }
      var words = line.Split(new[] {' ', '	'}, StringSplitOptions.RemoveEmptyEntries);
      if (section == null && (words[0] == "Shaders" || words[0] == "LodGroup")) { section = words[0]; sectionDepth = depth; continue; }
      if (section == "Shaders") {
        if (words[0].EndsWith(".sps", StringComparison.OrdinalIgnoreCase)) shaders.Add(null);
        else if (words[0] == "DiffuseSampler" && words.Length > 1 && shaders.Count > 0 && shaders[shaders.Count - 1] == null)
          shaders[shaders.Count - 1] = words[1];
      } else if (section == "LodGroup") {
        if (depth == sectionDepth + 1 && (words[0] == "High" || words[0] == "Med" || words[0] == "Low" || words[0] == "Vlow")) lod = words[0];
        foreach (var w in words)
          if (w.EndsWith(".mesh", StringComparison.OrdinalIgnoreCase) && lod == "High") meshes.Add(w);
      }
    }
    // Without a High entry, fall back to whatever level is present.
    if (meshes.Count == 0)
      foreach (var raw in lines)
        foreach (var w in raw.Split(new[] {' ', '\t'}, StringSplitOptions.RemoveEmptyEntries))
          if (w.EndsWith(".mesh", StringComparison.OrdinalIgnoreCase)) { meshes.Add(w); return; }
  }

  // ---- .mesh: geometry parts ----
  static int ReadMesh(string file, List<string> shaders, string folder) {
    var lines = File.ReadAllLines(file);
    int count = 0;
    for (int i = 0; i < lines.Length; ++i) {
      if (lines[i].Trim() != "Geometry") continue;
      int shader = 0;
      var indices = new List<int>();
      var vertices = new List<string>();
      int depth = 0, j = i + 1;
      string block = null;
      for (; j < lines.Length; ++j) {
        var line = lines[j].Trim();
        if (line.Length == 0) continue;
        if (line == "{") { ++depth; continue; }
        if (line == "}") { if (--depth == 0) break; block = null; continue; }
        var words = line.Split(new[] {' ', '\t'}, StringSplitOptions.RemoveEmptyEntries);
        if (depth == 1 && words[0] == "ShaderIndex" && words.Length > 1) shader = int.Parse(words[1], CultureInfo.InvariantCulture);
        else if (depth == 1 && (words[0] == "Indices" || words[0] == "Vertices")) block = words[0];
        else if (depth == 2 && block == "Indices") foreach (var w in words) indices.Add(int.Parse(w, CultureInfo.InvariantCulture));
        else if (depth == 2 && block == "Vertices") vertices.Add(line);
      }
      i = j;
      if (vertices.Count == 0 || indices.Count < 3) continue;
      Emit(Path.GetFileNameWithoutExtension(file) + (count > 0 ? " · " + (count + 1) : ""), vertices, indices,
           shader >= 0 && shader < shaders.Count ? shaders[shader] : null, folder);
      ++count;
    }
    if (count == 0) throw new InvalidDataException("no Geometry with Indices and Vertices in " + Path.GetFileName(file));
    return count;
  }

  static float[] Numbers(string field) {
    var words = field.Split(new[] {' ', '\t'}, StringSplitOptions.RemoveEmptyEntries);
    var values = new float[words.Length];
    for (int i = 0; i < words.Length; ++i) values[i] = float.Parse(words[i], CultureInfo.InvariantCulture);
    return values;
  }

  static void Emit(string name, List<string> lines, List<int> indices, string sampler, string folder) {
    int n = lines.Count;
    var positions = new float[n * 3];
    var normals = new float[n * 3];
    var uvs = new float[n * 2];
    bool hasNormals = true, hasUvs = true;
    for (int v = 0; v < n; ++v) {
      var fields = lines[v].Split('/');
      var p = Numbers(fields[0]);
      if (p.Length < 3) throw new InvalidDataException("vertex " + v + " has no position");
      // RAGE is Z-up and right-handed: (x, y, z) -> (x, z, -y).
      positions[v * 3] = p[0]; positions[v * 3 + 1] = p[2]; positions[v * 3 + 2] = -p[1];
      float[] normal = null, uv = null;
      for (int f = 1; f < fields.Length; ++f) {
        var values = Numbers(fields[f]);
        if (normal == null && values.Length == 3) normal = values;
        else if (uv == null && values.Length == 2) uv = values;
      }
      if (normal != null) { normals[v * 3] = normal[0]; normals[v * 3 + 1] = normal[2]; normals[v * 3 + 2] = -normal[1]; }
      else hasNormals = false;
      if (uv != null) { uvs[v * 2] = uv[0]; uvs[v * 2 + 1] = uv[1]; } // RAGE UVs already start at the image top
      else hasUvs = false;
    }
    foreach (var i in indices) if (i < 0 || i >= n) throw new InvalidDataException("index " + i + " outside " + n + " vertices");
    var texture = Texture(sampler, folder);
    if (Editor.AddTexturedMesh(name, positions, hasNormals ? normals : null, hasUvs ? uvs : null, indices.ToArray(),
                               texture, texture != null ? 1f : .8f, texture != null ? 1f : .8f, texture != null ? 1f : .8f, 1) < 0)
      throw new InvalidOperationException("engine rejected mesh " + name);
    if (sampler != null && texture == null) Native.Log("texture not found: " + sampler);
  }

  // A sampler names a texture: an image beside the model, or an .otx whose Image line points to one.
  static string Texture(string sampler, string folder) {
    if (string.IsNullOrEmpty(sampler)) return null;
    var name = sampler.Replace('\\', Path.DirectorySeparatorChar);
    foreach (var dir in new[] {folder, Path.Combine(folder, Path.GetFileNameWithoutExtension(name)), Path.Combine(folder, ".."), Path.Combine(folder, "textures")}) {
      foreach (var ext in new[] {"", ".dds", ".png", ".tga", ".jpg"}) {
        var file = Path.Combine(dir, name + ext);
        if (File.Exists(file) && ext.Length > 0) return Path.GetFullPath(file);
      }
      var otx = Path.Combine(dir, name + ".otx");
      if (!File.Exists(otx)) continue;
      foreach (var line in File.ReadAllLines(otx)) {
        var t = line.Trim();
        if (!t.StartsWith("Image ")) continue;
        var image = Path.Combine(Path.GetDirectoryName(otx), t.Substring(6).Trim().Replace('\\', Path.DirectorySeparatorChar));
        if (File.Exists(image)) return Path.GetFullPath(image);
      }
    }
    return null;
  }
}
// ---- Native RSC5 resources (GTA IV PC) ----
// File: "RSC" 05, u32 resource type, u32 flags, then a zlib stream holding the virtual
// (CPU) segment followed by the physical (GPU) segment. Pointers inside are 0x5XXXXXXX
// (virtual offset) or 0x6XXXXXXX (physical offset). The structure offsets below were
// read from game files and match what community tools document; only what an import
// needs is read: the High level of detail, vertex/index buffers, shader diffuse
// textures, the skeleton (to place fragment children such as wheels) and .wtd textures.
static class Rsc {
  const uint DiffuseSampler = 0x2B5170FD;   // RAGE name hash of the diffuse texture parameter

  sealed class Resource {
    public byte[] Data; public int Virtual; public string Name;
    public static Resource Load(string path) {
      var raw = File.ReadAllBytes(path);
      if (raw.Length < 14 || raw[0] != 'R' || raw[1] != 'S' || raw[2] != 'C')
        throw new InvalidDataException(Path.GetFileName(path) + " is not an RSC resource");
      if (raw[3] != 5) throw new InvalidDataException(Path.GetFileName(path) + ": RSC version " + raw[3] + " (only GTA IV's version 5 is read)");
      uint flags = BitConverter.ToUInt32(raw, 8);
      int virt = (int)((flags & 0x7FF) << (int)(((flags >> 11) & 0xF) + 8));
      long phys = (long)((flags >> 15) & 0x7FF) << (int)(((flags >> 26) & 0xF) + 8);
      if (virt <= 0 || virt + phys > 512L << 20) throw new InvalidDataException(Path.GetFileName(path) + ": implausible segment sizes");
      var data = new byte[virt + phys];
      // zlib: skip the 2-byte header, the rest is a raw deflate stream.
      using (var z = new System.IO.Compression.DeflateStream(new MemoryStream(raw, 14, raw.Length - 14), System.IO.Compression.CompressionMode.Decompress)) {
        int at = 0, n;
        while (at < data.Length && (n = z.Read(data, at, data.Length - at)) > 0) at += n;
        if (at < virt) throw new InvalidDataException(Path.GetFileName(path) + ": compressed data ends early");
      }
      return new Resource { Data = data, Virtual = virt, Name = Path.GetFileName(path) };
    }
    public uint U32(int o) { Check(o, 4); return BitConverter.ToUInt32(Data, o); }
    public int U16(int o) { Check(o, 2); return BitConverter.ToUInt16(Data, o); }
    public float F32(int o) { Check(o, 4); return BitConverter.ToSingle(Data, o); }
    void Check(int o, int n) { if (o < 0 || o + n > Data.Length) throw new InvalidDataException(Name + ": offset 0x" + o.ToString("x") + " outside the file"); }
    // Pointer at offset o -> file offset, or -1 for null / not a resource pointer.
    public int Ptr(int o) { return At(U32(o)); }
    public int At(uint p) {
      long off = (p >> 28) == 5 ? p & 0x0FFFFFFF : (p >> 28) == 6 ? Virtual + (long)(p & 0x0FFFFFFF) : -1;
      return off >= 0 && off < Data.Length ? (int)off : -1;
    }
    public string Text(int o) {
      if (o < 0) return null;
      int e = o; while (e < Data.Length && Data[e] != 0 && e - o < 512) ++e;
      return System.Text.Encoding.ASCII.GetString(Data, o, e - o);
    }
  }

  // "pack:/Wheel_LOD0.dds" -> "wheel_lod0"
  static string Key(string name) {
    if (name == null) return null;
    int slash = Math.Max(name.LastIndexOf('/'), Math.Max(name.LastIndexOf('\\'), name.LastIndexOf(':')));
    name = name.Substring(slash + 1);
    if (name.EndsWith(".dds", StringComparison.OrdinalIgnoreCase)) name = name.Substring(0, name.Length - 4);
    return name.ToLowerInvariant();
  }

  sealed class Part { public List<float> P = new List<float>(), N = new List<float>(), T = new List<float>(); public List<int> I = new List<int>(); public bool Normals = true, Uvs = true; }

  // A drawable's High LOD, grouped by diffuse texture.
  static Dictionary<string, Part> Drawable(Resource r, int dr, List<string> shaderTextures, out int geometries) {
    geometries = 0;
    var groups = new Dictionary<string, Part>();
    if (dr < 0) return groups;
    int group = r.Ptr(dr + 0x08);
    if (group >= 0) {
      shaderTextures.Clear();
      int list = r.Ptr(group + 0x08), count = r.U16(group + 0x0C);
      for (int i = 0; i < count && list >= 0; ++i) shaderTextures.Add(Diffuse(r, r.Ptr(list + 4 * i)));
    }
    int lod = r.Ptr(dr + 0x40);
    if (lod < 0) return groups;
    int models = r.Ptr(lod), modelCount = r.U16(lod + 4);
    for (int m = 0; m < modelCount && models >= 0; ++m) {
      int model = r.Ptr(models + 4 * m);
      if (model < 0) continue;
      int geoms = r.Ptr(model + 4), count = r.U16(model + 8), map = r.Ptr(model + 0x10);
      for (int g = 0; g < count && geoms >= 0; ++g) {
        int shader = map >= 0 ? r.U16(map + 2 * g) : -1;
        string tex = shader >= 0 && shader < shaderTextures.Count ? shaderTextures[shader] : null;
        Part part;
        if (!groups.TryGetValue(tex ?? "", out part)) groups[tex ?? ""] = part = new Part();
        if (Geometry(r, r.Ptr(geoms + 4 * g), part)) ++geometries;
      }
    }
    return groups;
  }

  static string Diffuse(Resource r, int shader) {
    if (shader < 0) return null;
    int values = r.Ptr(shader + 0x14), types = r.Ptr(shader + 0x24), hashes = r.Ptr(shader + 0x34);
    int count = (int)Math.Min(r.U32(shader + 0x1C), 64u);
    if (values < 0 || types < 0 || hashes < 0) return null;
    for (int i = 0; i < count; ++i)
      if (r.Data[types + i] == 0 && r.U32(hashes + 4 * i) == DiffuseSampler) {
        int texture = r.Ptr(values + 4 * i);
        return texture >= 0 ? Key(r.Text(r.Ptr(texture + 0x14))) : null;
      }
    return null;
  }

  // Vertex element sizes by declaration type (half, float, packed 4-byte forms).
  static readonly int[] ElementSize = {2, 4, 6, 8, 4, 8, 12, 16, 4, 4, 4, 0, 0, 0, 0, 0};

  static bool Geometry(Resource r, int g, Part part) {
    if (g < 0) return false;
    int vb = r.Ptr(g + 0x0C), ib = r.Ptr(g + 0x1C);
    if (vb < 0 || ib < 0) return false;
    int vertices = r.U16(vb + 4), data = r.Ptr(vb + 8), stride = r.U16(vb + 0x0C), decl = r.Ptr(vb + 0x10);
    int indices = (int)r.U32(ib + 4), idata = r.Ptr(ib + 8);
    if (data < 0 || decl < 0 || idata < 0 || vertices == 0 || indices < 3) return false;
    uint usage = r.U32(decl);
    ulong kinds = (ulong)r.U32(decl + 8) | (ulong)r.U32(decl + 12) << 32;
    var offset = new int[16]; var kind = new int[16]; int at = 0;
    for (int s = 0; s < 16; ++s) {
      offset[s] = -1;
      if ((usage >> s & 1) == 0) continue;
      kind[s] = (int)(kinds >> (4 * s) & 15); offset[s] = at; at += ElementSize[kind[s]];
    }
    if (at != stride || offset[0] != 0 || kind[0] != 6)
      throw new InvalidDataException("unsupported vertex layout 0x" + usage.ToString("x") + " (stride " + stride + ")");
    if (data + (long)vertices * stride > r.Data.Length || idata + (long)indices * 2 > r.Data.Length)
      throw new InvalidDataException("vertex or index data outside the file");
    bool normals = offset[3] >= 0 && kind[3] == 6, uvs = offset[6] >= 0 && (kind[6] == 5 || kind[6] == 1);
    int baseIndex = part.P.Count / 3;
    for (int v = 0; v < vertices; ++v) {
      int o = data + v * stride;
      float x = r.F32(o), y = r.F32(o + 4), z = r.F32(o + 8);
      part.P.Add(x); part.P.Add(z); part.P.Add(-y);   // RAGE Z-up -> Y-up
      if (normals) { int n = o + offset[3]; part.N.Add(r.F32(n)); part.N.Add(r.F32(n + 8)); part.N.Add(-r.F32(n + 4)); }
      else { part.N.Add(0); part.N.Add(1); part.N.Add(0); }
      if (uvs) {
        int t = o + offset[6];
        if (kind[6] == 5) { part.T.Add(r.F32(t)); part.T.Add(r.F32(t + 4)); }
        else { part.T.Add(Half(r.U16(t))); part.T.Add(Half(r.U16(t + 2))); }
      } else { part.T.Add(0); part.T.Add(0); }
    }
    part.Normals &= normals; part.Uvs &= uvs;
    for (int i = 0; i + 2 < indices; i += 3)
      for (int k = 0; k < 3; ++k) {
        int index = r.U16(idata + 2 * (i + k));
        if (index >= vertices) throw new InvalidDataException("index " + index + " outside " + vertices + " vertices");
        part.I.Add(baseIndex + index);
      }
    return true;
  }

  static float Half(int h) {
    int sign = h >> 15, exp = h >> 10 & 31, man = h & 1023;
    float v = exp == 0 ? man / 1024f * (1f / 16384) : exp == 31 ? float.PositiveInfinity : (1 + man / 1024f) * (float)Math.Pow(2, exp - 15);
    return sign != 0 ? -v : v;
  }

  // Bone world positions from the skeleton (Y-up), by bone index.
  static List<KeyValuePair<string, float[]>> Bones(Resource r, int skeleton) {
    var bones = new List<KeyValuePair<string, float[]>>();
    if (skeleton < 0) return bones;
    int list = r.Ptr(skeleton), count = r.U16(skeleton + 0x14);
    for (int i = 0; i < count && list >= 0 && i < 1024; ++i) {
      int b = list + i * 0xE0;
      float x = r.F32(b + 0x60), y = r.F32(b + 0x64), z = r.F32(b + 0x68);
      bones.Add(new KeyValuePair<string, float[]>(r.Text(r.Ptr(b)) ?? ("bone" + i), new[] {x, z, -y}));
    }
    return bones;
  }

  sealed class Mesh { public string Name, Texture; public float[] P, N, T; public int[] I; public float C; }
  static readonly List<Mesh> pending = new List<Mesh>();

  public static void Import(string path) {
    pending.Clear();
    var r = Resource.Load(path);
    var ext = Path.GetExtension(path).ToLowerInvariant();
    var stem = Path.GetFileNameWithoutExtension(path);
    var textures = new Textures(Path.GetDirectoryName(Path.GetFullPath(path)), stem);
    var shaders = new List<string>();
    int meshes = 0, geometries = 0;
    if (ext == ".wft") {
      // fragType: +0xB4 main drawable, +0xD4 child list (each child: +0x0E bone index, +0x90 drawable).
      int main = r.Ptr(0xB4);
      if (main < 0) throw new InvalidDataException(r.Name + ": no drawable in the fragment");
      int n;
      meshes += Emit(stem, Drawable(r, main, shaders, out n), textures, null); geometries += n;
      var bones = Bones(r, r.Ptr(main + 0x0C));
      var children = new List<int>();
      int list = r.Ptr(0xD4);
      uint childType = list >= 0 && r.Ptr(list) >= 0 ? r.U32(r.Ptr(list)) : 0;
      for (int i = 0; list >= 0 && i < 256; ++i) {
        int c = r.Ptr(list + 4 * i);
        if (c < 0 || r.U32(c) != childType) break;
        children.Add(c);
      }
      // Vehicles keep one wheel mesh (usually on wheel_lf) and reuse it on every wheel bone.
      Dictionary<string, Part> wheel = null; string wheelBone = null;
      var placed = new List<KeyValuePair<int, Dictionary<string, Part>>>();
      foreach (var c in children) {
        int bone = r.U16(c + 0x0E);
        var parts = Drawable(r, r.Ptr(c + 0x90), shaders, out n); geometries += n;
        string name = bone < bones.Count ? bones[bone].Key : null;
        if (parts.Count > 0 && name != null && name.StartsWith("wheel_") && wheel == null) { wheel = parts; wheelBone = name; }
        placed.Add(new KeyValuePair<int, Dictionary<string, Part>>(bone, parts));
      }
      foreach (var entry in placed) {
        if (entry.Key >= bones.Count) continue;
        var name = bones[entry.Key].Key; var parts = entry.Value;
        bool mirrored = false;
        if (parts.Count == 0 && wheel != null && name.StartsWith("wheel_")) {
          parts = wheel; mirrored = Side(name) != Side(wheelBone);
        }
        if (parts.Count == 0) continue;
        meshes += Emit(stem + " · " + name, parts, textures, Place(bones[entry.Key].Value, mirrored));
      }
    } else if (ext == ".wdr") {
      int n;
      meshes += Emit(stem, Drawable(r, 0, shaders, out n), textures, null); geometries += n;
    } else {
      // Dictionary: +0x10 name hashes, +0x18 drawable list (pointer, u16 count).
      int list = r.Ptr(0x18), count = r.U16(0x1C);
      for (int i = 0; i < count && list >= 0; ++i) {
        int n;
        meshes += Emit(stem + " · " + (i + 1), Drawable(r, r.Ptr(list + 4 * i), shaders, out n), textures, null); geometries += n;
      }
    }
    if (meshes == 0) throw new InvalidDataException(r.Name + ": no geometry in the High level of detail");
    // RAGE models are centred on their origin; stand the whole import on the ground.
    float floor = float.PositiveInfinity;
    foreach (var m in pending) for (int i = 1; i < m.P.Length; i += 3) floor = Math.Min(floor, m.P[i]);
    foreach (var m in pending) {
      for (int i = 1; i < m.P.Length; i += 3) m.P[i] -= floor;
      if (Editor.AddTexturedMesh(m.Name, m.P, m.N, m.T, m.I, m.Texture, m.C, m.C, m.C, 1) < 0)
        throw new InvalidOperationException("engine rejected mesh " + m.Name);
    }
    Native.Log("GTA IV " + r.Name + ": " + geometries + " geometries in " + meshes + " meshes, " + textures.Found + " textures from " + textures.Sources +
               (textures.Missing.Count > 0 ? "; not in any .wtd here: " + string.Join(", ", textures.Missing) : ""));
  }

  static char Side(string wheel) { var s = wheel.Substring(6); return s.Length > 0 ? s[0] : '?'; }

  // Translation to a bone, and for a wheel reused on the other side a half turn about the up axis.
  static Func<float[], int, float[]> Place(float[] at, bool turn) {
    return (v, normal) => {
      float x = turn ? -v[0] : v[0], z = turn ? -v[2] : v[2];
      return normal != 0 ? new[] {x, v[1], z} : new[] {x + at[0], v[1] + at[1], z + at[2]};
    };
  }

  static int Emit(string name, Dictionary<string, Part> groups, Textures textures, Func<float[], int, float[]> place) {
    int count = 0;
    foreach (var g in groups) {
      var part = g.Value;
      if (part.I.Count < 3) continue;
      var p = part.P.ToArray(); var nrm = part.N.ToArray();
      if (place != null)
        for (int i = 0; i < p.Length; i += 3) {
          var q = place(new[] {p[i], p[i + 1], p[i + 2]}, 0); p[i] = q[0]; p[i + 1] = q[1]; p[i + 2] = q[2];
          var m = place(new[] {nrm[i], nrm[i + 1], nrm[i + 2]}, 1); nrm[i] = m[0]; nrm[i + 1] = m[1]; nrm[i + 2] = m[2];
        }
      var file = textures.Get(g.Key);
      float c = file != null ? 1f : .75f;
      var label = groups.Count > 1 && g.Key.Length > 0 ? name + " · " + g.Key : name;
      pending.Add(new Mesh {Name = label, P = p, N = part.Normals ? nrm : null, T = part.Uvs ? part.T.ToArray() : null, I = part.I.ToArray(), Texture = file, C = c});
      ++count;
    }
    return count;
  }

  // Texture dictionaries (.wtd) beside the model: the one with the model's name first.
  sealed class Textures {
    readonly Dictionary<string, KeyValuePair<Resource, int>> entries = new Dictionary<string, KeyValuePair<Resource, int>>();
    readonly Dictionary<string, string> written = new Dictionary<string, string>();
    public readonly List<string> Missing = new List<string>();
    public int Found; public string Sources = "no .wtd";
    string output;
    public Textures(string folder, string stem) {
      var files = new List<string>(Directory.GetFiles(folder, "*.wtd"));
      files.Sort((a, b) => (Path.GetFileNameWithoutExtension(b).Equals(stem, StringComparison.OrdinalIgnoreCase) ? 1 : 0) -
                           (Path.GetFileNameWithoutExtension(a).Equals(stem, StringComparison.OrdinalIgnoreCase) ? 1 : 0));
      var used = new List<string>();
      foreach (var file in files) {
        Resource r;
        try { r = Resource.Load(file); } catch (Exception e) { Native.Log("skipped " + Path.GetFileName(file) + ": " + e.Message); continue; }
        // Dictionary: +0x18 texture list (pointer, u16 count).
        int list = r.Ptr(0x18), count = r.U16(0x1C);
        for (int i = 0; i < count && list >= 0; ++i) {
          int t = r.Ptr(list + 4 * i);
          var key = t >= 0 ? Key(r.Text(r.Ptr(t + 0x14))) : null;
          if (key != null && !entries.ContainsKey(key)) entries[key] = new KeyValuePair<Resource, int>(r, t);
        }
        used.Add(Path.GetFileName(file));
      }
      if (used.Count > 0) Sources = string.Join(", ", used);
      output = Editor.OutputFolder() ?? Path.Combine(folder, stem + "_textures");
    }
    public string Get(string key) {
      if (string.IsNullOrEmpty(key)) return null;
      string file;
      if (written.TryGetValue(key, out file)) return file;
      KeyValuePair<Resource, int> e;
      if (!entries.TryGetValue(key, out e)) { if (!Missing.Contains(key)) Missing.Add(key); written[key] = null; return null; }
      file = Dds(e.Key, e.Value, key);
      written[key] = file;
      if (file != null) ++Found;
      return file;
    }
    // Writes the top mip level as a .dds the engine reads (DXT1, DXT5 or 32-bit BGRA).
    string Dds(Resource r, int t, string key) {
      int w = r.U16(t + 0x1C), h = r.U16(t + 0x1E), data = r.Ptr(t + 0x48);
      uint format = r.U32(t + 0x20);
      bool dxt1 = format == 0x31545844, dxt5 = format == 0x35545844, argb = format == 21;
      if (!(dxt1 || dxt5 || argb) || data < 0 || w == 0 || h == 0) { Native.Log("texture " + key + ": format 0x" + format.ToString("x") + " not converted"); return null; }
      int size = argb ? w * h * 4 : Math.Max(1, (w + 3) / 4) * Math.Max(1, (h + 3) / 4) * (dxt1 ? 8 : 16);
      if (data + (long)size > r.Data.Length) return null;
      Directory.CreateDirectory(output);
      var safe = new System.Text.StringBuilder();
      foreach (var ch in key) safe.Append(char.IsLetterOrDigit(ch) || ch == '_' || ch == '-' ? ch : '_');
      var path = Path.Combine(output, safe + ".dds");
      using (var f = new BinaryWriter(File.Create(path))) {
        f.Write(0x20534444u); f.Write(124u); f.Write(argb ? 0x100Fu : 0x81007u); f.Write((uint)h); f.Write((uint)w);
        f.Write((uint)(argb ? w * 4 : size)); f.Write(0u); f.Write(1u);
        for (int i = 0; i < 11; ++i) f.Write(0u);
        f.Write(32u);
        if (argb) { f.Write(0x41u); f.Write(0u); f.Write(32u); f.Write(0x00FF0000u); f.Write(0x0000FF00u); f.Write(0x000000FFu); f.Write(0xFF000000u); }
        else { f.Write(0x4u); f.Write(format); for (int i = 0; i < 5; ++i) f.Write(0u); }
        f.Write(0x1000u); f.Write(0u); f.Write(0u); f.Write(0u); f.Write(0u);
        f.Write(r.Data, data, size);
      }
      return path;
    }
  }
}
}
