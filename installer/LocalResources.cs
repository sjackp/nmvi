// Rebuilds a mod's UI resources from the player's own data.rpf.
// recipe.txt names byte ranges to read and how to arrange them; it holds none of the game's content.
// C# 5, so Windows PowerShell 5.1 can compile it without extra tools.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

public static class LocalResources
{
    // One RBF0 item: an element (Name set) or a raw text run (Name null).
    sealed class Node
    {
        public string Name;
        public int Kind;
        public byte[] Data;
        public List<Node> Attributes = new List<Node>();
        public List<Node> Children = new List<Node>();
    }

    sealed class Reader
    {
        readonly byte[] data;
        readonly List<string> names = new List<string>();
        int offset = 8;
        public readonly List<Node> Order = new List<Node>();   // preorder, the numbering the recipe uses

        public Reader(byte[] bytes)
        {
            data = bytes;
            // Header: RBF0, FFFB marker, version 1 (eight-byte numbers).
            if (data.Length < 10 || Encoding.ASCII.GetString(data, 0, 4) != "RBF0" || data[4] != 0xFB || data[5] != 0xFF || U16(6) != 1)
                throw new InvalidDataException("unexpected RBF header");
            Element(Next16());
            if (offset != data.Length) throw new InvalidDataException("trailing RBF data");
        }
        int U16(int at) { return data[at] | data[at + 1] << 8; }
        int Next16() { int v = U16(offset); offset += 2; return v; }
        byte[] Take(int count)
        {
            if (count < 0 || offset + count > data.Length) throw new InvalidDataException("truncated RBF");
            var result = new byte[count];
            Buffer.BlockCopy(data, offset, result, 0, count);
            offset += count;
            return result;
        }
        Node Element(int token)
        {
            int kind = token >> 12, index = token & 4095;
            if (index == names.Count) names.Add(Encoding.UTF8.GetString(Take(Next16())));
            var node = new Node { Name = names[index], Kind = kind };
            Order.Add(node);
            switch (kind)
            {
                case 1: case 4: node.Data = Take(8); return node;
                case 2: case 3: node.Data = new byte[0]; return node;
                case 5: node.Data = Take(12); return node;
                case 6: node.Data = Take(2 + U16(offset)); return node;
                case 0: break;
                default: throw new InvalidDataException("unknown RBF kind " + kind);
            }
            node.Data = Take(4);
            for (int n = Next16(); n > 0; n--) node.Attributes.Add(Element(Next16()));
            for (int child; (child = Next16()) != 0xFFFF; )
            {
                if (child != 0xFFFD) { node.Children.Add(Element(child)); continue; }
                var text = new Node();
                Order.Add(text);
                text.Data = Take(BitConverter.ToInt32(Take(4), 0));
                node.Children.Add(text);
            }
            return node;
        }
    }

    static byte[] Encode(Node root)
    {
        var names = new Dictionary<string, int>();
        var stream = new MemoryStream();
        var w = new BinaryWriter(stream);
        w.Write(new byte[] { 0x52, 0x42, 0x46, 0x30, 0xFB, 0xFF, 1, 0 });
        Write(w, names, root);
        w.Flush();
        return stream.ToArray();
    }
    static void Write(BinaryWriter w, Dictionary<string, int> names, Node node)
    {
        if (node.Name == null) { w.Write((ushort)0xFFFD); w.Write(node.Data.Length); w.Write(node.Data); return; }
        int index;
        bool known = names.TryGetValue(node.Name, out index);
        if (!known) names[node.Name] = index = names.Count;
        w.Write((ushort)(node.Kind << 12 | index));
        if (!known) { var name = Encoding.UTF8.GetBytes(node.Name); w.Write((ushort)name.Length); w.Write(name); }
        w.Write(node.Data);
        if (node.Kind != 0) return;
        w.Write((ushort)node.Attributes.Count);
        foreach (var a in node.Attributes) Write(w, names, a);
        foreach (var c in node.Children) Write(w, names, c);
        w.Write((ushort)0xFFFF);
    }

    static string Hash(byte[] bytes)
    {
        using (var sha = SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
    }
    static byte[] Unhex(string s)
    {
        var b = new byte[s.Length / 2];
        for (int i = 0; i < b.Length; i++) b[i] = Convert.ToByte(s.Substring(i * 2, 2), 16);
        return b;
    }

    // Entries are plain zlib, in 64 KiB pieces. Read only; nothing is decrypted.
    static byte[] Inflate(FileStream archive, int size, string[] pieces)
    {
        var result = new byte[size];
        int done = 0;
        foreach (var piece in pieces)
        {
            long at = Convert.ToInt64(piece, 16);
            if (at + 2 >= archive.Length) throw new InvalidDataException("data.rpf is shorter than expected");
            archive.Position = at + 2;   // skip the zlib header
            int want = Math.Min(65536, size - done);
            using (var z = new DeflateStream(archive, CompressionMode.Decompress, true))
                for (int got; want > 0; want -= got, done += got)
                    if ((got = z.Read(result, done, want)) == 0) throw new InvalidDataException("short resource");
        }
        if (done != size) throw new InvalidDataException("short resource");
        return result;
    }

    sealed class Source { public byte[] Bytes; public List<Node> Nodes; }

    public static Dictionary<string, byte[]> Build(string recipe, string dataRpf)
    {
        var lines = File.ReadAllLines(recipe);
        var sources = new List<Source>();
        var outputs = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        using (var archive = new FileStream(dataRpf, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
        {
            for (int at = 0; at < lines.Length; at++)
            {
                var f = lines[at].Split(' ');
                if (lines[at].Length == 0 || f[0] == "#") continue;
                if (f[0] == "source")   // source <size> <sha256> <offset>...
                {
                    var pieces = new string[f.Length - 3];
                    Array.Copy(f, 3, pieces, 0, pieces.Length);
                    byte[] bytes = null;
                    try { bytes = Inflate(archive, int.Parse(f[1]), pieces); } catch (InvalidDataException) { }
                    if (bytes == null || Hash(bytes) != f[2])
                        throw new InvalidDataException("This data.rpf is not the supported, unmodified 1.0.2.1 (1794606036) file: entry " + f[3] + " does not match.");
                    sources.Add(new Source { Bytes = bytes });
                }
                else if (f[0] == "copy") Add(outputs, f[1], f[2], sources[int.Parse(f[3])].Bytes);
                else if (f[0] == "tree")
                {
                    var built = new List<Node>();
                    at++;
                    var root = Op(lines, ref at, sources, built);
                    at--;
                    Add(outputs, f[1], f[2], Encode(root));
                }
                else throw new InvalidDataException("recipe line " + (at + 1));
            }
        }
        return outputs;
    }
    static void Add(Dictionary<string, byte[]> outputs, string path, string hash, byte[] bytes)
    {
        if (Hash(bytes) != hash) throw new InvalidDataException(path + " did not build to the tested version");
        outputs.Add(path, bytes);
    }

    // = s n      whole subtree n of source s
    // ^ n        new subtree n built earlier in this file
    // " hex      text run
    // + name kind data attributes children      new element, followed by its parts
    static Node Op(string[] lines, ref int at, List<Source> sources, List<Node> built)
    {
        var f = lines[at++].Split(' ');
        if (f[0] == "=")
        {
            var source = sources[int.Parse(f[1])];
            if (source.Nodes == null) source.Nodes = new Reader(source.Bytes).Order;
            return source.Nodes[int.Parse(f[2])];
        }
        if (f[0] == "^") return built[int.Parse(f[1])];
        if (f[0] == "\"") return new Node { Data = Unhex(f[1]) };
        if (f[0] != "+") throw new InvalidDataException("recipe line " + at);
        var node = new Node { Name = f[1], Kind = int.Parse(f[2]), Data = Unhex(f[3]) };
        built.Add(node);
        for (int n = int.Parse(f[4]); n > 0; n--) node.Attributes.Add(Op(lines, ref at, sources, built));
        for (int n = int.Parse(f[5]); n > 0; n--) node.Children.Add(Op(lines, ref at, sources, built));
        return node;
    }
}
