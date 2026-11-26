// GTA IV openFormats importer plugin for RollingMesh Engine.
// Reads OpenIV openFormats text drawables: .odr (shaders + LOD group) and the .mesh
// files they list, or a single .mesh. Native .wdr / .wdd / .wft resources are not
// read: export them to openFormats with OpenIV first.
//
// There is no published specification; the layout follows community converters:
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
  public static string Extensions() { return ".odr;.mesh"; }

  public static void Import(string path) {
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
}
