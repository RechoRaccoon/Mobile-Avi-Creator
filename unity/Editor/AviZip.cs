using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;

namespace AviCreator
{
    /// <summary>Writes a zip entry by entry straight to disk. Images are already compressed, so they are stored as they are.</summary>
    public sealed class AviZipWriter : IDisposable
    {
        readonly BinaryWriter m_Out;
        readonly MemoryStream m_Central = new MemoryStream();
        int m_Count;

        public AviZipWriter(string path) => m_Out = new BinaryWriter(new FileStream(path, FileMode.Create, FileAccess.Write));

        public void Add(string name, byte[] raw, bool compress)
        {
            byte[] packed = raw;
            if (compress)
            {
                var ms = new MemoryStream();
                using (var d = new DeflateStream(ms, CompressionLevel.Fastest, true)) d.Write(raw, 0, raw.Length);
                if (ms.Length < raw.Length) packed = ms.ToArray();
            }
            long offset = m_Out.BaseStream.Position;
            if (offset + packed.LongLength > uint.MaxValue) throw new IOException("The avatar is larger than 4 GB.");
            byte[] title = Encoding.UTF8.GetBytes(name);
            m_Out.Write(0x04034b50u);
            Header(m_Out, title, raw, packed);
            m_Out.Write((ushort)0); // extra
            m_Out.Write(title);
            m_Out.Write(packed);

            var c = new BinaryWriter(m_Central);
            c.Write(0x02014b50u);
            c.Write((ushort)20); // made by
            Header(c, title, raw, packed);
            c.Write((ushort)0); c.Write((ushort)0); c.Write((ushort)0); c.Write((ushort)0); // extra, comment, disk, attributes
            c.Write(0u);
            c.Write((uint)offset);
            c.Write(title);
            c.Flush();
            m_Count++;
        }

        uint m_Crc; byte[] m_CrcOf;
        void Header(BinaryWriter w, byte[] title, byte[] raw, byte[] packed)
        {
            if (m_CrcOf != raw) { m_Crc = Crc32(raw); m_CrcOf = raw; }
            w.Write((ushort)20);
            w.Write((ushort)0x0800); // UTF-8 names
            w.Write((ushort)(packed == raw ? 0 : 8));
            w.Write((ushort)0); w.Write((ushort)0x21); // 1980-01-01
            w.Write(m_Crc);
            w.Write((uint)packed.Length);
            w.Write((uint)raw.Length);
            w.Write((ushort)title.Length);
        }

        public void Finish()
        {
            uint at = (uint)m_Out.BaseStream.Position;
            m_Out.Write(m_Central.ToArray());
            m_Out.Write(0x06054b50u);
            m_Out.Write((ushort)0); m_Out.Write((ushort)0);
            m_Out.Write((ushort)m_Count); m_Out.Write((ushort)m_Count);
            m_Out.Write((uint)m_Central.Length);
            m_Out.Write(at);
            m_Out.Write((ushort)0);
            m_Out.Flush();
        }

        public void Dispose() => m_Out.Dispose();

        static uint[] s_Table;
        static uint Crc32(byte[] data)
        {
            if (s_Table == null)
            {
                var t = new uint[256];
                for (uint n = 0; n < 256; n++)
                {
                    uint c = n;
                    for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    t[n] = c;
                }
                s_Table = t;
            }
            uint crc = 0xFFFFFFFFu;
            foreach (byte b in data) crc = s_Table[(crc ^ b) & 0xFF] ^ (crc >> 8);
            return crc ^ 0xFFFFFFFFu;
        }
    }

    /// <summary>Reads zip entries one at a time, so a large zip never sits in memory as a whole.</summary>
    public sealed class AviZipReader : IDisposable
    {
        struct Entry { public int method; public long packed, raw, local; }

        readonly FileStream m_File;
        readonly Dictionary<string, Entry> m_Entries = new Dictionary<string, Entry>(StringComparer.Ordinal);

        public IEnumerable<string> Names => m_Entries.Keys;

        public AviZipReader(string path)
        {
            m_File = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            try { ReadIndex(); }
            catch { m_File.Dispose(); throw; }
        }

        void ReadIndex()
        {
            var tail = Slice(Math.Max(0, m_File.Length - 65557), (int)Math.Min(65557, m_File.Length));
            int e = tail.Length - 22;
            while (e >= 0 && U32(tail, e) != 0x06054b50u) e--;
            if (e < 0) throw new InvalidDataException("Not a zip file.");
            int count = U16(tail, e + 10), at = 0;
            var dir = Slice(U32(tail, e + 16), (int)U32(tail, e + 12));
            for (int i = 0; i < count; i++)
            {
                if (at + 46 > dir.Length || U32(dir, at) != 0x02014b50u) throw new InvalidDataException("Damaged zip file.");
                int name = U16(dir, at + 28);
                m_Entries[Encoding.UTF8.GetString(dir, at + 46, name).Replace('\\', '/')] =
                    new Entry { method = U16(dir, at + 10), packed = U32(dir, at + 20), raw = U32(dir, at + 24), local = U32(dir, at + 42) };
                at += 46 + name + U16(dir, at + 30) + U16(dir, at + 32);
            }
        }

        public byte[] Get(string name)
        {
            if (!m_Entries.TryGetValue(name, out var e)) return null;
            var h = Slice(e.local, 30);
            var packed = Slice(e.local + 30 + U16(h, 26) + U16(h, 28), (int)e.packed);
            if (e.method == 0) return packed;
            if (e.method != 8) throw new InvalidDataException("Unsupported zip compression.");
            var raw = new byte[e.raw];
            using (var d = new DeflateStream(new MemoryStream(packed), CompressionMode.Decompress)) Fill(d, raw);
            return raw;
        }

        byte[] Slice(long at, int length)
        {
            var b = new byte[length];
            m_File.Position = at;
            Fill(m_File, b);
            return b;
        }

        static void Fill(Stream s, byte[] b)
        {
            for (int got = 0; got < b.Length;)
            {
                int n = s.Read(b, got, b.Length - got);
                if (n <= 0) throw new InvalidDataException("Damaged zip file.");
                got += n;
            }
        }

        static int U16(byte[] b, int i) => b[i] | (b[i + 1] << 8);
        static uint U32(byte[] b, int i) => (uint)(b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24));

        public void Dispose() => m_File.Dispose();
    }
}
