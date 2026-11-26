// Minecraft NBT importer plugin for RollingMesh Engine.
// Java Edition structure files (.nbt, saved by structure blocks) and Sponge
// schematics (.schem, versions 2 and 3) become one mesh per block type: one-metre
// cubes with faces hidden between solid neighbours. Partial blocks (slabs, stairs,
// fences...) are shown as full cubes.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;

namespace Rme {
public static class Importer {
  public static string Extensions() { return ".nbt;.schem"; }

  public static void Import(string path) {
    var root = Nbt.Read(File.ReadAllBytes(path));
    var blocks = new Dictionary<long, string>();
    int sx, sy, sz;
    if (root.ContainsKey("palette") || root.ContainsKey("palettes")) Structure(root, blocks, out sx, out sy, out sz);
    else Schematic(root, blocks, out sx, out sy, out sz);
    Native.Log("NBT " + Path.GetFileName(path) + ": " + sx + "x" + sy + "x" + sz + ", " + blocks.Count + " blocks");
    Build(blocks);
  }

  // ---- Structure block files: size, palette, blocks[{pos, state}] ----
  static void Structure(Dictionary<string, object> root, Dictionary<long, string> blocks, out int sx, out int sy, out int sz) {
    var size = (List<object>)root["size"];
    sx = (int)size[0]; sy = (int)size[1]; sz = (int)size[2];
    // Several palettes exist for random variants; the first is the saved look.
    var palette = root.ContainsKey("palette") ? (List<object>)root["palette"]
                                              : (List<object>)((List<object>)root["palettes"])[0];
    var names = new List<string>();
    foreach (Dictionary<string, object> state in palette) names.Add((string)state["Name"]);
    foreach (Dictionary<string, object> block in (List<object>)root["blocks"]) {
      var pos = (List<object>)block["pos"];
      int index = (int)block["state"];
      if (index < 0 || index >= names.Count) throw new InvalidDataException("block state outside the palette");
      Put(blocks, (int)pos[0], (int)pos[1], (int)pos[2], names[index]);
    }
  }

  // ---- Sponge schematics: Palette {name: id}, BlockData varints, index = x + z*W + y*W*L ----
  static void Schematic(Dictionary<string, object> root, Dictionary<long, string> blocks, out int sx, out int sy, out int sz) {
    if (root.ContainsKey("Schematic")) root = (Dictionary<string, object>)root["Schematic"]; // version 3
    sx = Convert.ToInt32(root["Width"]); sy = Convert.ToInt32(root["Height"]); sz = Convert.ToInt32(root["Length"]);
    Dictionary<string, object> paletteTag;
    byte[] data;
    if (root.ContainsKey("Blocks")) { // version 3
      var b = (Dictionary<string, object>)root["Blocks"];
      paletteTag = (Dictionary<string, object>)b["Palette"]; data = (byte[])b["Data"];
    } else {
      paletteTag = (Dictionary<string, object>)root["Palette"]; data = (byte[])root["BlockData"];
    }
    var names = new Dictionary<int, string>();
    foreach (var e in paletteTag) names[(int)e.Value] = e.Key;
    int i = 0;
    for (long n = 0; i < data.Length; ++n) {
      int value = 0, shift = 0;
      while (true) {
        if (i >= data.Length) throw new InvalidDataException("truncated block data");
        byte b = data[i++];
        value |= (b & 0x7f) << shift;
        if ((b & 0x80) == 0) break;
        shift += 7;
        if (shift > 28) throw new InvalidDataException("bad varint");
      }
      long x = n % sx, z = (n / sx) % sz, y = n / ((long)sx * sz);
      string name;
      if (y < sy && names.TryGetValue(value, out name)) Put(blocks, (int)x, (int)y, (int)z, name);
    }
  }

  static void Put(Dictionary<long, string> blocks, int x, int y, int z, string name) {
    int cut = name.IndexOf('[');
    if (cut >= 0) name = name.Substring(0, cut); // block states such as [facing=north]
    if (name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air" ||
        name == "minecraft:structure_void" || name == "minecraft:barrier" || name == "minecraft:light") return;
    blocks[Key(x, y, z)] = name;
  }
  static long Key(int x, int y, int z) { return ((long)(uint)(x & 0xFFFFF) << 40) | ((long)(uint)(y & 0xFFFFF) << 20) | (long)(uint)(z & 0xFFFFF); }

  // Faces between two opaque blocks are never visible.
  static bool Clear(string name) {
    return name.Contains("glass") || name.Contains("leaves") || name.Contains("water") || name.Contains("ice") ||
           name.EndsWith("_slab") || name.Contains("stairs") || name.Contains("fence") || name.Contains("wall") ||
           name.Contains("door") || name.Contains("pane") || name.Contains("torch") || name.Contains("flower") ||
           name.Contains("grass") && !name.Contains("grass_block") || name.Contains("carpet") || name.Contains("rail") ||
           name.Contains("sign") || name.Contains("button") || name.Contains("lantern") || name.Contains("chain");
  }

  static readonly int[][] Faces = {
    new[] {1, 0, 0}, new[] {-1, 0, 0}, new[] {0, 1, 0}, new[] {0, -1, 0}, new[] {0, 0, 1}, new[] {0, 0, -1}};
  // Corners of each face, counter-clockwise seen from outside.
  static readonly float[][] Quads = {
    new float[] {1,0,0, 1,1,0, 1,1,1, 1,0,1}, new float[] {0,0,1, 0,1,1, 0,1,0, 0,0,0},
    new float[] {0,1,1, 1,1,1, 1,1,0, 0,1,0}, new float[] {0,0,0, 1,0,0, 1,0,1, 0,0,1},
    new float[] {1,0,1, 1,1,1, 0,1,1, 0,0,1}, new float[] {0,0,0, 0,1,0, 1,1,0, 1,0,0}};

  static void Build(Dictionary<long, string> blocks) {
    var groups = new Dictionary<string, KeyValuePair<List<float>, List<int>>>();
    foreach (var block in blocks) {
      long k = block.Key;
      int x = (int)(k >> 40), y = (int)((k >> 20) & 0xFFFFF), z = (int)(k & 0xFFFFF);
      KeyValuePair<List<float>, List<int>> g;
      if (!groups.TryGetValue(block.Value, out g)) groups[block.Value] = g = new KeyValuePair<List<float>, List<int>>(new List<float>(), new List<int>());
      bool clear = Clear(block.Value);
      for (int f = 0; f < 6; ++f) {
        string other;
        if (blocks.TryGetValue(Key(x + Faces[f][0], y + Faces[f][1], z + Faces[f][2]), out other) &&
            (!Clear(other) || (clear && other == block.Value))) continue;
        int first = g.Key.Count / 3;
        for (int c = 0; c < 12; c += 3) { g.Key.Add(x + Quads[f][c]); g.Key.Add(y + Quads[f][c + 1]); g.Key.Add(z + Quads[f][c + 2]); }
        g.Value.AddRange(new[] {first, first + 1, first + 2, first, first + 2, first + 3});
      }
    }
    foreach (var g in groups) {
      if (g.Value.Value.Count == 0) continue;
      float[] c = Colour(g.Key);
      if (Editor.AddMesh(g.Key, g.Value.Key.ToArray(), g.Value.Value.ToArray(), c[0], c[1], c[2], 1) < 0)
        throw new InvalidOperationException("engine rejected mesh " + g.Key);
    }
  }

  static readonly string[] Dyes = {"light_blue", "light_gray", "white", "orange", "magenta", "yellow", "lime", "pink", "gray", "cyan", "purple", "blue", "brown", "green", "red", "black"};
  static readonly float[][] DyeColours = {
    new[] {.23f, .70f, .86f}, new[] {.62f, .62f, .59f}, new[] {.93f, .93f, .93f}, new[] {.94f, .46f, .08f},
    new[] {.74f, .27f, .71f}, new[] {.97f, .78f, .16f}, new[] {.44f, .73f, .1f}, new[] {.93f, .55f, .67f},
    new[] {.24f, .26f, .28f}, new[] {.09f, .54f, .57f}, new[] {.47f, .17f, .68f}, new[] {.21f, .22f, .62f},
    new[] {.45f, .28f, .16f}, new[] {.33f, .43f, .11f}, new[] {.63f, .15f, .13f}, new[] {.08f, .08f, .1f}};
  static readonly string[] Words = {"grass_block", "dirt", "sand", "gravel", "cobblestone", "stone_brick", "deepslate", "stone", "andesite", "diorite", "granite",
    "oak", "spruce", "birch", "jungle", "acacia", "dark_oak", "mangrove", "cherry", "leaves", "glass", "water", "lava", "brick", "iron", "gold", "diamond", "emerald",
    "snow", "ice", "netherrack", "obsidian", "quartz", "bookshelf", "crafting_table", "furnace", "torch", "lantern", "hay", "pumpkin", "melon", "clay", "terracotta"};
  static readonly float[][] WordColours = {
    new[] {.37f, .6f, .26f}, new[] {.53f, .38f, .26f}, new[] {.86f, .81f, .6f}, new[] {.52f, .5f, .48f}, new[] {.47f, .47f, .47f}, new[] {.48f, .48f, .48f},
    new[] {.3f, .3f, .32f}, new[] {.5f, .5f, .5f}, new[] {.53f, .53f, .54f}, new[] {.74f, .74f, .74f}, new[] {.6f, .41f, .34f},
    new[] {.72f, .58f, .36f}, new[] {.45f, .34f, .2f}, new[] {.84f, .78f, .55f}, new[] {.66f, .48f, .33f}, new[] {.69f, .37f, .2f}, new[] {.26f, .17f, .08f},
    new[] {.46f, .21f, .21f}, new[] {.89f, .7f, .68f}, new[] {.24f, .5f, .17f}, new[] {.78f, .9f, .95f}, new[] {.2f, .38f, .85f}, new[] {.98f, .45f, .1f},
    new[] {.59f, .32f, .25f}, new[] {.82f, .82f, .82f}, new[] {.98f, .82f, .25f}, new[] {.4f, .88f, .85f}, new[] {.2f, .75f, .35f},
    new[] {.96f, .98f, .98f}, new[] {.6f, .75f, .98f}, new[] {.45f, .17f, .17f}, new[] {.08f, .05f, .14f}, new[] {.92f, .9f, .86f}, new[] {.55f, .4f, .25f},
    new[] {.6f, .42f, .25f}, new[] {.45f, .45f, .45f}, new[] {1f, .85f, .4f}, new[] {.85f, .65f, .3f}, new[] {.8f, .7f, .2f}, new[] {.85f, .5f, .1f},
    new[] {.5f, .7f, .2f}, new[] {.62f, .64f, .7f}, new[] {.6f, .37f, .27f}};
  static float[] Colour(string name) {
    for (int i = 0; i < Dyes.Length; ++i)
      if (name.Contains(Dyes[i] + "_") && !name.Contains("light_" + Dyes[i])) return DyeColours[i];
    for (int i = 0; i < Words.Length; ++i)
      if (name.Contains(Words[i])) return WordColours[i];
    // Unknown blocks get a steady colour of their own.
    uint h = 2166136261;
    foreach (char ch in name) h = (h ^ ch) * 16777619;
    return new[] {.35f + (h & 255) / 512f, .35f + ((h >> 8) & 255) / 512f, .35f + ((h >> 16) & 255) / 512f};
  }
}

// ---- NBT (Java Edition: big-endian, gzip / zlib / raw) ----
static class Nbt {
  public static Dictionary<string, object> Read(byte[] bytes) {
    Stream stream = new MemoryStream(bytes);
    if (bytes.Length > 2 && bytes[0] == 0x1f && bytes[1] == 0x8b) stream = Inflate(new GZipStream(stream, CompressionMode.Decompress));
    else if (bytes.Length > 2 && bytes[0] == 0x78) { stream.Position = 2; stream = Inflate(new DeflateStream(stream, CompressionMode.Decompress)); }
    var r = new BinaryReader(stream);
    if (r.ReadByte() != 10) throw new InvalidDataException("NBT root is not a compound (Bedrock files are not supported)");
    String(r);
    return (Dictionary<string, object>)Payload(r, 10, 0);
  }
  static Stream Inflate(Stream s) { var m = new MemoryStream(); s.CopyTo(m); m.Position = 0; return m; }
  static byte[] Be(BinaryReader r, int n) { var b = r.ReadBytes(n); if (b.Length != n) throw new EndOfStreamException(); if (BitConverter.IsLittleEndian) Array.Reverse(b); return b; }
  static int Int(BinaryReader r) { return BitConverter.ToInt32(Be(r, 4), 0); }
  static string String(BinaryReader r) { int n = BitConverter.ToUInt16(Be(r, 2), 0); return Encoding.UTF8.GetString(r.ReadBytes(n)); }
  static int Count(BinaryReader r) { int n = Int(r); if (n < 0 || n > 64 * 1024 * 1024) throw new InvalidDataException("bad NBT length"); return n; }
  static object Payload(BinaryReader r, int type, int depth) {
    if (depth > 512) throw new InvalidDataException("NBT nested too deeply");
    switch (type) {
    case 1: return (int)r.ReadSByte();
    case 2: return (int)BitConverter.ToInt16(Be(r, 2), 0);
    case 3: return Int(r);
    case 4: return BitConverter.ToInt64(Be(r, 8), 0);
    case 5: return BitConverter.ToSingle(Be(r, 4), 0);
    case 6: return BitConverter.ToDouble(Be(r, 8), 0);
    case 7: return r.ReadBytes(Count(r));
    case 8: return String(r);
    case 9: {
      int element = r.ReadByte(), n = Count(r);
      var list = new List<object>(Math.Min(n, 65536));
      for (int i = 0; i < n; ++i) list.Add(Payload(r, element, depth + 1));
      return list;
    }
    case 10: {
      var map = new Dictionary<string, object>();
      for (int t; (t = r.ReadByte()) != 0;) map[String(r)] = Payload(r, t, depth + 1);
      return map;
    }
    case 11: { int n = Count(r); var a = new List<object>(n); for (int i = 0; i < n; ++i) a.Add(Int(r)); return a; }
    case 12: { int n = Count(r); var a = new long[n]; for (int i = 0; i < n; ++i) a[i] = BitConverter.ToInt64(Be(r, 8), 0); return a; }
    default: throw new InvalidDataException("unknown NBT tag " + type);
    }
  }
}
}
