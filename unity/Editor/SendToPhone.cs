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
            var materialCulls = new List<int>();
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
                materialCulls.Add(CullOf(m));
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
                Mesh mesh = null;
                if (r is SkinnedMeshRenderer smr) mesh = smr.sharedMesh;
                else if (r.TryGetComponent(out MeshFilter filter)) mesh = filter.sharedMesh;
                if (mesh == null) continue;
                var world = WorldPositions(r, mesh);
                var toRoot = root.worldToLocalMatrix;
                var o = new MeshOut { name = AnimationUtility.CalculateTransformPath(r.transform, root) };
                var uv = mesh.uv;
                o.positions = new Vector3[world.Length];
                for (int i = 0; i < world.Length; i++)
                {
                    var p = toRoot.MultiplyPoint3x4(world[i]);
                    o.positions[i] = new Vector3(-p.x, p.y, p.z);
                }
                o.uvs = uv != null && uv.Length == world.Length ? uv : new Vector2[world.Length];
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

            if (layerInfo.Count > 0) zip.PutText("layers/info.txt", string.Join("\n", layerInfo) + "\n");
            string builder = Mavi.BuilderTextPath(avatar.name);
            if (phoneMeshes != null && File.Exists(builder)) zip.Put("builder.txt", File.ReadAllBytes(builder));

            zip.Put("scene.bin", WriteScene(textureFiles, manifest.materials, materialColors, materialTextures, materialCulls, meshes));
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
        /// Every vertex where the renderer draws it now, in world space and Unity's own vertex order. A skinned mesh is
        /// skinned here on the CPU the way Unity does it (blendshapes at their current weights, then each bone's
        /// bindpose and current matrix, any number of bones per vertex), so the result never depends on how BakeMesh
        /// treats the renderer's scale. A skinned mesh without bones, like a mesh renderer, follows its own transform.
        /// </summary>
        static Vector3[] WorldPositions(Renderer r, Mesh mesh)
        {
            var v = mesh.vertices;
            var smr = r as SkinnedMeshRenderer;
            if (smr != null) ApplyBlendShapes(smr, mesh, v);

            var bones = smr != null ? smr.bones : null;
            var bindposes = mesh.bindposes;
            var perVertex = mesh.GetBonesPerVertex();
            var weights = mesh.GetAllBoneWeights();
            bool skinned = bones != null && bones.Length > 0 && bindposes.Length > 0 && perVertex.Length == v.Length;
            var self = r.transform.localToWorldMatrix;
            if (!skinned)
            {
                for (int i = 0; i < v.Length; i++) v[i] = self.MultiplyPoint3x4(v[i]);
                return v;
            }

            var skin = new Matrix4x4[bindposes.Length];
            for (int b = 0; b < skin.Length; b++)
            {
                var bone = b < bones.Length ? bones[b] : null;
                skin[b] = bone != null ? bone.localToWorldMatrix * bindposes[b] : self;
            }
            int at = 0;
            for (int i = 0; i < v.Length; i++)
            {
                int n = perVertex[i];
                if (n == 0) { v[i] = self.MultiplyPoint3x4(v[i]); continue; }
                Vector3 sum = Vector3.zero;
                float total = 0;
                for (int k = 0; k < n; k++)
                {
                    var w = weights[at + k];
                    if (w.boneIndex < 0 || w.boneIndex >= skin.Length || w.weight <= 0) continue;
                    sum += skin[w.boneIndex].MultiplyPoint3x4(v[i]) * w.weight;
                    total += w.weight;
                }
                at += n;
                v[i] = total > 0 ? sum / total : self.MultiplyPoint3x4(v[i]);
            }
            return v;
        }

        /// <summary>Adds each blendshape at the renderer's current weight, blending between frames the way Unity does.</summary>
        static void ApplyBlendShapes(SkinnedMeshRenderer smr, Mesh mesh, Vector3[] v)
        {
            var lo = new Vector3[v.Length];
            var hi = new Vector3[v.Length];
            for (int s = 0; s < mesh.blendShapeCount; s++)
            {
                float w = smr.GetBlendShapeWeight(s);
                int frames = mesh.GetBlendShapeFrameCount(s);
                if (Mathf.Approximately(w, 0) || frames == 0) continue;
                float first = mesh.GetBlendShapeFrameWeight(s, 0);
                if (frames == 1 || w <= first)
                {
                    // Up to the first frame, the shape scales from nothing.
                    mesh.GetBlendShapeFrameVertices(s, 0, hi, null, null);
                    float t = Mathf.Abs(first) > 1e-5f ? w / first : 0;
                    for (int i = 0; i < v.Length; i++) v[i] += hi[i] * t;
                    continue;
                }
                int h = 1;
                while (h < frames - 1 && mesh.GetBlendShapeFrameWeight(s, h) < w) h++;
                float wl = mesh.GetBlendShapeFrameWeight(s, h - 1), wh = mesh.GetBlendShapeFrameWeight(s, h);
                mesh.GetBlendShapeFrameVertices(s, h - 1, lo, null, null);
                mesh.GetBlendShapeFrameVertices(s, h, hi, null, null);
                float f = (w - wl) / Mathf.Max(wh - wl, 1e-5f);
                for (int i = 0; i < v.Length; i++) v[i] += Vector3.LerpUnclamped(lo[i], hi[i], f);
            }
        }

        /// <summary>Which faces the material hides, as Unity's CullMode: 0 none, 1 front, 2 back (most shaders' default).</summary>
        static int CullOf(Material m)
        {
            foreach (string p in new[] { "_Cull", "_CullMode" })
                if (m.HasProperty(p)) return Mathf.Clamp(Mathf.RoundToInt(m.GetFloat(p)), 0, 2);
            return 2;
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
        /// scene.bin, little-endian: "MAVS", version; textures (file); materials (name, rgba, texture, cull);
        /// meshes (name, vertex count, xyz, uv, parts of (material, index count, indices)). Strings are a byte count and UTF-8.
        /// </summary>
        static byte[] WriteScene(List<string> textureFiles, List<Mavi.MaterialInfo> materials, List<Color> colors,
            List<int> materialTextures, List<int> culls, List<MeshOut> meshes)
        {
            var ms = new MemoryStream();
            using (var w = new BinaryWriter(ms, Encoding.UTF8, true))
            {
                void Str(string s) { var b = Encoding.UTF8.GetBytes(s ?? ""); w.Write((uint)b.Length); w.Write(b); }
                w.Write(Encoding.ASCII.GetBytes("MAVS"));
                w.Write((uint)Mavi.SceneVersion);
                w.Write((uint)textureFiles.Count);
                foreach (var f in textureFiles) Str(f);
                w.Write((uint)materials.Count);
                for (int i = 0; i < materials.Count; i++)
                {
                    Str(materials[i].name);
                    var c = colors[i];
                    w.Write(c.r); w.Write(c.g); w.Write(c.b); w.Write(c.a);
                    w.Write(materialTextures[i]);
                    w.Write(culls[i]);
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
