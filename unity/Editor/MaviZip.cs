using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;

namespace MobileAviCreator
{
    /// <summary>
    /// The .mavi container: a plain zip. Written and read here with DeflateStream (in System.dll), so the package
    /// needs no extra assembly references. Reads what Android's java.util.zip writes, data descriptors included.
    /// </summary>
    public sealed class MaviZip
    {
        readonly Dictionary<string, byte[]> m_Entries = new Dictionary<string, byte[]>(StringComparer.Ordinal);

        public IEnumerable<string> Names => m_Entries.Keys;
        public bool Has(string name) => m_Entries.ContainsKey(name);
        public byte[] Get(string name) => m_Entries.TryGetValue(name, out var b) ? b : null;
        public string GetText(string name) { var b = Get(name); return b == null ? null : Encoding.UTF8.GetString(b); }
        public void Put(string name, byte[] data) => m_Entries[name] = data;
        public void PutText(string name, string text) => m_Entries[name] = Encoding.UTF8.GetBytes(text);

        // ------------------------------------------------------------------ write

        public void Save(string path)
        {
            using (var file = new FileStream(path, FileMode.Create, FileAccess.Write))
            using (var w = new BinaryWriter(file))
            {
                var central = new MemoryStream();
                var c = new BinaryWriter(central);
                int count = 0;
                foreach (var kv in m_Entries)
                {
                    byte[] name = Encoding.UTF8.GetBytes(kv.Key);
                    byte[] raw = kv.Value;
                    byte[] packed = Deflate(raw);
                    bool store = packed.Length >= raw.Length;
                    if (store) packed = raw;
                    uint crc = Crc32(raw);
                    uint offset = (uint)file.Position;

                    w.Write(0x04034b50u);
                    w.Write((ushort)20);
                    w.Write((ushort)0x0800);  // names are UTF-8
                    w.Write((ushort)(store ? 0 : 8));
                    w.Write((ushort)0); w.Write((ushort)0x21);  // time, date: 1980-01-01
                    w.Write(crc);
                    w.Write((uint)packed.Length);
                    w.Write((uint)raw.Length);
                    w.Write((ushort)name.Length);
                    w.Write((ushort)0);
                    w.Write(name);
                    w.Write(packed);

                    c.Write(0x02014b50u);
                    c.Write((ushort)20); c.Write((ushort)20);
                    c.Write((ushort)0x0800);
                    c.Write((ushort)(store ? 0 : 8));
                    c.Write((ushort)0); c.Write((ushort)0x21);
                    c.Write(crc);
                    c.Write((uint)packed.Length);
                    c.Write((uint)raw.Length);
                    c.Write((ushort)name.Length);
                    c.Write((ushort)0); c.Write((ushort)0);  // extra, comment
                    c.Write((ushort)0); c.Write((ushort)0);  // disk, internal attributes
                    c.Write(0u);                             // external attributes
                    c.Write(offset);
                    c.Write(name);
                    count++;
                }
                c.Flush();
                uint centralOffset = (uint)file.Position;
                w.Write(central.ToArray());
                w.Write(0x06054b50u);
                w.Write((ushort)0); w.Write((ushort)0);
                w.Write((ushort)count); w.Write((ushort)count);
                w.Write((uint)central.Length);
                w.Write(centralOffset);
                w.Write((ushort)0);
            }
        }

        static byte[] Deflate(byte[] raw)
        {
            var ms = new MemoryStream();
            using (var d = new DeflateStream(ms, CompressionMode.Compress, true)) d.Write(raw, 0, raw.Length);
            return ms.ToArray();
        }

        // ------------------------------------------------------------------ read

        public static MaviZip Load(string path)
        {
            byte[] data = File.ReadAllBytes(path);
            int eocd = -1;
            for (int i = data.Length - 22; i >= Math.Max(0, data.Length - 22 - 65535); i--)
                if (U32(data, i) == 0x06054b50u) { eocd = i; break; }
            if (eocd < 0) throw new InvalidDataException("Not a .mavi file.");

            int count = U16(data, eocd + 10);
            int at = (int)U32(data, eocd + 16);
            var zip = new MaviZip();
            for (int e = 0; e < count; e++)
            {
                if (U32(data, at) != 0x02014b50u) throw new InvalidDataException("Damaged .mavi file.");
                int method = U16(data, at + 10);
                int packedSize = (int)U32(data, at + 20);
                int rawSize = (int)U32(data, at + 24);
                int nameLen = U16(data, at + 28), extraLen = U16(data, at + 30), commentLen = U16(data, at + 32);
                int local = (int)U32(data, at + 42);
                string name = Encoding.UTF8.GetString(data, at + 46, nameLen);
                at += 46 + nameLen + extraLen + commentLen;
                if (name.EndsWith("/")) continue;

                int start = local + 30 + U16(data, local + 26) + U16(data, local + 28);
                byte[] raw;
                if (method == 0)
                {
                    raw = new byte[rawSize];
                    Buffer.BlockCopy(data, start, raw, 0, rawSize);
                }
                else if (method == 8)
                {
                    raw = new byte[rawSize];
                    using (var d = new DeflateStream(new MemoryStream(data, start, packedSize), CompressionMode.Decompress))
                    {
                        int got = 0;
                        while (got < rawSize)
                        {
                            int n = d.Read(raw, got, rawSize - got);
                            if (n <= 0) throw new InvalidDataException("Damaged .mavi file.");
                            got += n;
                        }
                    }
                }
                else throw new InvalidDataException("Unsupported compression in .mavi file.");
                zip.m_Entries[name] = raw;
            }
            return zip;
        }

        static int U16(byte[] b, int i) => b[i] | (b[i + 1] << 8);
        static uint U32(byte[] b, int i) => (uint)(b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24));

        static uint[] s_Crc;
        static uint Crc32(byte[] data)
        {
            if (s_Crc == null)
            {
                s_Crc = new uint[256];
                for (uint n = 0; n < 256; n++)
                {
                    uint c = n;
                    for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    s_Crc[n] = c;
                }
            }
            uint crc = 0xFFFFFFFFu;
            foreach (byte b in data) crc = s_Crc[(crc ^ b) & 0xFF] ^ (crc >> 8);
            return crc ^ 0xFFFFFFFFu;
        }
    }
}
