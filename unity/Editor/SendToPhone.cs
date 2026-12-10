using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace MobileAviCreator
{
    /// <summary>
    /// Writes an avatar as a .mavi file for the phone: its meshes as they look in the scene right now, each material's
    /// base color texture, and the layers and builder meshes from earlier trips. Nothing in the project changes.
    /// </summary>
    public static class SendToPhone
    {
        static readonly string[] k_RawImages = { ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".psd" };

        public static void Export(GameObject avatar, string path)
        {
            var root = avatar.transform;
            var zip = new MaviZip();
            var manifest = new Mavi.Manifest { avatarId = Mavi.Id(avatar), avatarName = avatar.name };

            var materialIndex = new Dictionary<Material, int>();
            var textureIndex = new Dictionary<Texture, int>();
            var textureFiles = new List<string>();
            var materialTextures = new List<int>();
            var materialColors = new List<Color>();
            var layerInfo = new List<string>();  // visibility per layer, from the first texture that has layers

            int MaterialOf(Material m)
            {
                if (m == null) return -1;
                if (materialIndex.TryGetValue(m, out int found)) return found;
                int index = manifest.materials.Count;
                materialIndex[m] = index;
                string prop = Mavi.MainTextureProperty(m);
                var tex = prop != null ? m.GetTexture(prop) : null;
                manifest.materials.Add(new Mavi.MaterialInfo { id = Mavi.Id(m), name = m.name, property = prop ?? "" });
                materialColors.Add(m.HasProperty("_Color") ? m.color : Color.white);
                int t = -1;
                if (tex != null)
                {
                    if (!textureIndex.TryGetValue(tex, out t))
                    {
                        t = manifest.textures.Count;
                        textureIndex[tex] = t;
                        manifest.textures.Add(new Mavi.TextureInfo { id = Mavi.Id(tex), name = tex.name });
                        textureFiles.Add(AddTexture(zip, tex, t, layerInfo));
                    }
                    manifest.textures[t].materials.Add(index);
                }
                materialTextures.Add(t);
                return index;
            }

            var meshes = new List<MeshOut>();
            var phoneMeshes = root.Find(Mavi.PhoneMeshesName);
            foreach (var r in Mavi.Renderers(avatar))
            {
                if (phoneMeshes != null && r.transform.IsChildOf(phoneMeshes)) continue;  // they go as builder.txt
                var mesh = Capture(r, root, out Matrix4x4 toRoot);
                if (mesh == null) continue;
                try
                {
                    var o = new MeshOut { name = AnimationUtility.CalculateTransformPath(r.transform, root) };
                    var v = mesh.vertices;
                    var uv = mesh.uv;
                    o.positions = new Vector3[v.Length];
                    for (int i = 0; i < v.Length; i++)
                    {
                        var p = toRoot.MultiplyPoint3x4(v[i]);
                        o.positions[i] = new Vector3(-p.x, p.y, p.z);
                    }
                    o.uvs = uv != null && uv.Length == v.Length ? uv : new Vector2[v.Length];
                    var mats = r.sharedMaterials;
                    for (int s = 0; s < mesh.subMeshCount; s++)
                    {
                        if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                        var tris = mesh.GetTriangles(s);
                        for (int i = 0; i + 2 < tris.Length; i += 3) (tris[i + 1], tris[i + 2]) = (tris[i + 2], tris[i + 1]);
                        int mat = MaterialOf(s < mats.Length ? mats[s] : null);
                        o.parts.Add((mat, tris));
                    }
                    meshes.Add(o);
                }
                finally
                {
                    if (r is SkinnedMeshRenderer) UnityEngine.Object.DestroyImmediate(mesh);
                }
            }

            if (layerInfo.Count > 0) zip.PutText("layers/info.txt", string.Join("\n", layerInfo) + "\n");
            string builder = Mavi.BuilderTextPath(avatar.name);
            if (phoneMeshes != null && File.Exists(builder)) zip.Put("builder.txt", File.ReadAllBytes(builder));

            zip.Put("scene.bin", WriteScene(textureFiles, manifest.materials, materialColors, materialTextures, meshes));
            zip.PutText("manifest.json", JsonUtility.ToJson(manifest, true));
            zip.Save(path);
        }

        class MeshOut
        {
            public string name;
            public Vector3[] positions;
            public Vector2[] uvs;
            public List<(int material, int[] indices)> parts = new List<(int, int[])>();
        }

        /// <summary>
        /// The renderer's mesh as drawn now (a skinned mesh in its current pose and blendshapes, in Unity's own vertex
        /// order), and the matrix from its vertices to the avatar root. A skinned mesh is a new copy the caller destroys.
        /// </summary>
        static Mesh Capture(Renderer r, Transform root, out Matrix4x4 toRoot)
        {
            toRoot = Matrix4x4.identity;
            var t = r.transform;
            if (r is SkinnedMeshRenderer smr)
            {
                if (smr.sharedMesh == null) return null;
                var baked = new Mesh { hideFlags = HideFlags.HideAndDontSave };
                smr.BakeMesh(baked);  // without the renderer's own scale
                toRoot = root.worldToLocalMatrix * Matrix4x4.TRS(t.position, t.rotation, Vector3.one);
                return baked;
            }
            var filter = r.GetComponent<MeshFilter>();
            if (filter == null || filter.sharedMesh == null) return null;
            toRoot = root.worldToLocalMatrix * t.localToWorldMatrix;
            return filter.sharedMesh;
        }

        /// <summary>Adds a texture's picture (its bottom layer when it has layers) and its upper layers. Returns the file name.</summary>
        static string AddTexture(MaviZip zip, Texture tex, int index, List<string> layerInfo)
        {
            string assetPath = AssetDatabase.GetAssetPath(tex);
            if (!string.IsNullOrEmpty(assetPath))
            {
                string layers = Mavi.LayersFolder(assetPath);
                string info = Path.Combine(layers, "info.txt");
                string bottom = Path.Combine(layers, "0.png");
                if (File.Exists(info) && File.Exists(bottom))
                {
                    var lines = File.ReadAllLines(info).Where(l => l.Trim().Length > 0).ToList();
                    for (int k = 1; k < lines.Count; k++)
                    {
                        string file = Path.Combine(layers, k + ".png");
                        if (File.Exists(file)) zip.Put($"layers/{k}_{index}.png", File.ReadAllBytes(file));
                    }
                    for (int k = layerInfo.Count; k < lines.Count; k++) layerInfo.Add(lines[k].Trim() == "0" ? "0" : "1");
                    string name = $"textures/{index}.png";
                    zip.Put(name, File.ReadAllBytes(bottom));
                    return name;
                }

                string ext = Path.GetExtension(assetPath).ToLowerInvariant();
                if (k_RawImages.Contains(ext))
                {
                    string name = $"textures/{index}{ext}";
                    zip.Put(name, File.ReadAllBytes(assetPath));
                    return name;
                }
            }
            string png = $"textures/{index}.png";
            zip.Put(png, ReadPixels(tex, assetPath));
            return png;
        }

        /// <summary>Any texture as a PNG at its imported size, through the GPU, so compressed and unreadable ones work too.</summary>
        static byte[] ReadPixels(Texture tex, string assetPath)
        {
            var importer = string.IsNullOrEmpty(assetPath) ? null : AssetImporter.GetAtPath(assetPath) as TextureImporter;
            bool linear = importer != null && !importer.sRGBTexture;
            int w = Mathf.Max(1, tex.width), h = Mathf.Max(1, tex.height);
            var rt = RenderTexture.GetTemporary(w, h, 0, RenderTextureFormat.ARGB32,
                linear ? RenderTextureReadWrite.Linear : RenderTextureReadWrite.sRGB);
            var previous = RenderTexture.active;
            var copy = new Texture2D(w, h, TextureFormat.RGBA32, false, linear);
            try
            {
                Graphics.Blit(tex, rt);
                RenderTexture.active = rt;
                copy.ReadPixels(new Rect(0, 0, w, h), 0, 0);
                copy.Apply();
                return copy.EncodeToPNG();
            }
            finally
            {
                RenderTexture.active = previous;
                RenderTexture.ReleaseTemporary(rt);
                UnityEngine.Object.DestroyImmediate(copy);
            }
        }

        /// <summary>
        /// scene.bin, little-endian: "MAVS", version; textures (file); materials (name, rgba, texture);
        /// meshes (name, vertex count, xyz, uv, parts of (material, index count, indices)). Strings are a byte count and UTF-8.
        /// </summary>
        static byte[] WriteScene(List<string> textureFiles, List<Mavi.MaterialInfo> materials, List<Color> colors,
            List<int> materialTextures, List<MeshOut> meshes)
        {
            var ms = new MemoryStream();
            using (var w = new BinaryWriter(ms, Encoding.UTF8, true))
            {
                void Str(string s) { var b = Encoding.UTF8.GetBytes(s ?? ""); w.Write((uint)b.Length); w.Write(b); }
                w.Write(Encoding.ASCII.GetBytes("MAVS"));
                w.Write((uint)Mavi.Version);
                w.Write((uint)textureFiles.Count);
                foreach (var f in textureFiles) Str(f);
                w.Write((uint)materials.Count);
                for (int i = 0; i < materials.Count; i++)
                {
                    Str(materials[i].name);
                    var c = colors[i];
                    w.Write(c.r); w.Write(c.g); w.Write(c.b); w.Write(c.a);
                    w.Write(materialTextures[i]);
                }
                w.Write((uint)meshes.Count);
                foreach (var m in meshes)
                {
                    Str(m.name);
                    w.Write((uint)m.positions.Length);
                    foreach (var p in m.positions) { w.Write(p.x); w.Write(p.y); w.Write(p.z); }
                    foreach (var uv in m.uvs) { w.Write(uv.x); w.Write(uv.y); }
                    w.Write((uint)m.parts.Count);
                    foreach (var (material, indices) in m.parts)
                    {
                        w.Write(material);
                        w.Write((uint)indices.Length);
                        foreach (int i in indices) w.Write((uint)i);
                    }
                }
            }
            return ms.ToArray();
        }
    }
}
