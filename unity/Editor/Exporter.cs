using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace AviCreator
{
    /// <summary>
    /// Writes an avatar for the phone: its meshes as they stand in the scene now, its materials, and every texture at
    /// the full resolution of its source file. The project itself is left as it is.
    /// </summary>
    public static class Exporter
    {
        const string k_Temp = "Assets/AviCreatorTemp";

        /// <summary>save: the avatar's Avi Creator Essentials project, to send its layers along, or null. Returns how many went.</summary>
        public static int Export(GameObject avatar, string path, EssentialsSave save = null)
        {
            int layers = 0;
            var manifest = new ModelManifest { name = avatar.name, avatar = new AvatarInfo { name = avatar.name } };
            var materials = new Dictionary<Material, int>();
            var textures = new Dictionary<Texture, int>();
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var indices = new List<int>();
            string partial = path + ".part";
            try
            {
                using (var zip = new AviZipWriter(partial))
                {
                    var meshes = Avatars.Meshes(avatar).ToList();
                    for (int k = 0; k < meshes.Count; k++)
                    {
                        var (renderer, mesh) = meshes[k];
                        Progress(renderer.name, 0.3f * k / meshes.Count);
                        AddMesh(manifest, avatar, renderer, mesh, materials, positions, normals, uvs, indices);
                    }
                    if (indices.Count == 0) throw new InvalidOperationException("No meshes found on " + avatar.name + ".");
                    manifest.mesh.vertexCount = positions.Count;
                    manifest.mesh.indexCount = indices.Count;
                    zip.Add("mesh.bin", MeshBytes(positions, normals, uvs, indices), true);

                    int done = 0;
                    foreach (var kv in materials.OrderBy(m => m.Value))
                    {
                        Progress(kv.Key != null ? kv.Key.name : "", 0.3f + 0.7f * done++ / materials.Count);
                        AddTextures(zip, manifest, manifest.materials[kv.Value], kv.Key, textures, save, ref layers);
                    }
                    zip.Add("manifest.json", Encoding.UTF8.GetBytes(JsonUtility.ToJson(manifest)), true);
                    zip.Finish();
                }
                if (File.Exists(path)) File.Delete(path);
                File.Move(partial, path);
                return layers;
            }
            finally
            {
                EditorUtility.ClearProgressBar();
                if (File.Exists(partial)) File.Delete(partial);
                if (AssetDatabase.IsValidFolder(k_Temp)) AssetDatabase.DeleteAsset(k_Temp);
            }
        }

        static void Progress(string text, float t)
        {
            if (EditorUtility.DisplayCancelableProgressBar("Avi Creator", text, t)) throw new OperationCanceledException();
        }

        // ------------------------------------------------------------------ meshes

        static void AddMesh(ModelManifest manifest, GameObject avatar, Renderer renderer, Mesh mesh, Dictionary<Material, int> materials,
            List<Vector3> positions, List<Vector3> normals, List<Vector2> uvs, List<int> indices)
        {
            var readable = Readable(mesh);
            try
            {
                Pose(renderer, readable, out var p, out var n);
                var uv = readable.uv;
                if (uv.Length != p.Length) uv = new Vector2[p.Length];
                var toRoot = avatar.transform.worldToLocalMatrix;
                int first = positions.Count;
                for (int i = 0; i < p.Length; i++)
                {
                    // The phone is right-handed: mirror X here and turn every triangle around below.
                    var a = toRoot.MultiplyPoint3x4(p[i]);
                    var b = toRoot.MultiplyVector(n[i]).normalized;
                    positions.Add(new Vector3(-a.x, a.y, a.z));
                    normals.Add(new Vector3(-b.x, b.y, b.z));
                }
                uvs.AddRange(uv);

                int obj = manifest.objects.Count;
                string objPath = Avatars.PathOf(renderer.transform, avatar);
                manifest.objects.Add(new ModelManifest.Obj { name = renderer.name, path = objPath, active = Visible(renderer, avatar.transform) });
                var shared = renderer.sharedMaterials;
                // Extra materials are drawn over the last submesh; the first one of them is what covers it.
                for (int s = 0; s < readable.subMeshCount; s++)
                {
                    var tris = Triangles(readable, s);
                    if (tris == null || tris.Length == 0) continue;
                    var material = s < shared.Length ? shared[s] : null;
                    int start = indices.Count;
                    for (int i = 0; i + 2 < tris.Length; i += 3)
                    {
                        indices.Add(first + tris[i]);
                        indices.Add(first + tris[i + 2]);
                        indices.Add(first + tris[i + 1]);
                    }
                    int m = MaterialIndex(manifest, materials, material);
                    if (m < 0) { indices.RemoveRange(start, indices.Count - start); continue; }
                    manifest.materials[m].slots.Add(new Slot { path = objPath, slot = s });
                    manifest.submeshes.Add(new ModelManifest.Submesh { @object = obj, material = m, start = start, count = indices.Count - start });
                }
            }
            finally
            {
                if (readable != mesh) UnityEngine.Object.DestroyImmediate(readable);
            }
        }

        /// <summary>The mesh, or a readable copy when its import settings keep scripts out of it.</summary>
        static Mesh Readable(Mesh mesh)
        {
            if (mesh.isReadable) return mesh;
            var copy = UnityEngine.Object.Instantiate(mesh);
            copy.hideFlags = HideFlags.HideAndDontSave;
            var so = new SerializedObject(copy);
            var flag = so.FindProperty("m_IsReadable");
            if (flag != null) { flag.boolValue = true; so.ApplyModifiedPropertiesWithoutUndo(); }
            return copy;
        }

        static int[] Triangles(Mesh mesh, int submesh)
        {
            switch (mesh.GetTopology(submesh))
            {
                case MeshTopology.Triangles: return mesh.GetTriangles(submesh);
                case MeshTopology.Quads:
                    var q = mesh.GetIndices(submesh);
                    var t = new int[q.Length / 4 * 6];
                    for (int i = 0, o = 0; i + 3 < q.Length; i += 4)
                    {
                        t[o++] = q[i]; t[o++] = q[i + 1]; t[o++] = q[i + 2];
                        t[o++] = q[i]; t[o++] = q[i + 2]; t[o++] = q[i + 3];
                    }
                    return t;
                default: return null;
            }
        }

        static bool Visible(Renderer r, Transform root)
        {
            if (!r.enabled) return false;
            for (var t = r.transform; t != null && t != root; t = t.parent)
                if (!t.gameObject.activeSelf || t.CompareTag("EditorOnly")) return false;
            return true;
        }

        /// <summary>
        /// Every vertex and normal in world space where the renderer draws it now, in the mesh's own order. Skinning is done
        /// here (blendshapes at their weights, then the bones) so the result doesn't depend on how BakeMesh treats scale.
        /// </summary>
        static void Pose(Renderer renderer, Mesh mesh, out Vector3[] v, out Vector3[] n)
        {
            v = mesh.vertices;
            n = mesh.normals;
            if (n.Length != v.Length)
            {
                var copy = UnityEngine.Object.Instantiate(mesh);
                copy.RecalculateNormals();
                n = copy.normals;
                UnityEngine.Object.DestroyImmediate(copy);
                if (n.Length != v.Length) n = new Vector3[v.Length];
            }
            var smr = renderer as SkinnedMeshRenderer;
            if (smr != null) BlendShapes(smr, mesh, v, n);

            var self = renderer.transform.localToWorldMatrix;
            var selfNormal = self.inverse.transpose;
            var bones = smr != null ? smr.bones : Array.Empty<Transform>();
            var bind = mesh.bindposes;
            var counts = mesh.GetBonesPerVertex();
            var weights = mesh.GetAllBoneWeights();
            if (bones.Length == 0 || bind.Length == 0 || counts.Length != v.Length)
            {
                for (int i = 0; i < v.Length; i++) { v[i] = self.MultiplyPoint3x4(v[i]); n[i] = selfNormal.MultiplyVector(n[i]).normalized; }
                return;
            }
            var skin = new Matrix4x4[bind.Length];
            var skinNormal = new Matrix4x4[bind.Length];
            for (int b = 0; b < skin.Length; b++)
            {
                var bone = b < bones.Length ? bones[b] : null;
                skin[b] = bone != null ? bone.localToWorldMatrix * bind[b] : self;
                skinNormal[b] = Mathf.Abs(skin[b].determinant) > 1e-20f ? skin[b].inverse.transpose : skin[b];
            }
            for (int i = 0, at = 0; i < v.Length; at += counts[i], i++)
            {
                Vector3 p = Vector3.zero, q = Vector3.zero;
                float total = 0;
                for (int k = 0; k < counts[i]; k++)
                {
                    var w = weights[at + k];
                    if (w.weight <= 0 || w.boneIndex < 0 || w.boneIndex >= skin.Length) continue;
                    p += skin[w.boneIndex].MultiplyPoint3x4(v[i]) * w.weight;
                    q += skinNormal[w.boneIndex].MultiplyVector(n[i]).normalized * w.weight;
                    total += w.weight;
                }
                v[i] = total > 0 ? p / total : self.MultiplyPoint3x4(v[i]);
                n[i] = total > 0 ? q.normalized : selfNormal.MultiplyVector(n[i]).normalized;
            }
        }

        static void BlendShapes(SkinnedMeshRenderer smr, Mesh mesh, Vector3[] v, Vector3[] n)
        {
            var dv = new Vector3[v.Length];
            var dn = new Vector3[v.Length];
            void Add(int shape, int frame, float t)
            {
                if (Mathf.Approximately(t, 0)) return;
                mesh.GetBlendShapeFrameVertices(shape, frame, dv, dn, null);
                for (int i = 0; i < v.Length; i++) { v[i] += dv[i] * t; n[i] += dn[i] * t; }
            }
            for (int s = 0; s < mesh.blendShapeCount; s++)
            {
                float w = smr.GetBlendShapeWeight(s);
                int frames = mesh.GetBlendShapeFrameCount(s);
                if (Mathf.Approximately(w, 0) || frames == 0) continue;
                float first = mesh.GetBlendShapeFrameWeight(s, 0);
                if (frames == 1 || w <= first) { Add(s, 0, Mathf.Abs(first) > 1e-5f ? w / first : 0); continue; }
                int hi = 1;
                while (hi < frames - 1 && mesh.GetBlendShapeFrameWeight(s, hi) < w) hi++;
                float a = mesh.GetBlendShapeFrameWeight(s, hi - 1), b = mesh.GetBlendShapeFrameWeight(s, hi), f = (w - a) / Mathf.Max(b - a, 1e-5f);
                Add(s, hi - 1, 1 - f);
                Add(s, hi, f);
            }
        }

        /// <summary>Positions, normals, UVs, then 32-bit indices; little-endian.</summary>
        static byte[] MeshBytes(List<Vector3> p, List<Vector3> n, List<Vector2> uv, List<int> indices)
        {
            var floats = new float[p.Count * 8];
            int o = 0;
            foreach (var a in p) { floats[o++] = a.x; floats[o++] = a.y; floats[o++] = a.z; }
            foreach (var a in n) { floats[o++] = a.x; floats[o++] = a.y; floats[o++] = a.z; }
            foreach (var a in uv) { floats[o++] = a.x; floats[o++] = a.y; }
            var bytes = new byte[(floats.Length + indices.Count) * 4];
            Buffer.BlockCopy(floats, 0, bytes, 0, floats.Length * 4);
            Buffer.BlockCopy(indices.ToArray(), 0, bytes, floats.Length * 4, indices.Count * 4);
            return bytes;
        }

        // ------------------------------------------------------------------ materials

        static int MaterialIndex(ModelManifest manifest, Dictionary<Material, int> known, Material m)
        {
            if (m == null) return -1; // drawn as Unity's missing material; nothing to paint
            if (known.TryGetValue(m, out int index)) return index;
            index = manifest.materials.Count;
            known[m] = index;
            var (guid, id) = Avatars.IdOf(m);
            manifest.materials.Add(new ModelManifest.Mat
            {
                name = m.name, guid = guid, fileId = id, path = AssetDatabase.GetAssetPath(m), shader = m.shader != null ? m.shader.name : "",
                cull = Cull(m), mode = Mode(m), cutoff = m.HasProperty("_Cutoff") ? m.GetFloat("_Cutoff") : 0.5f,
                color = Rgba(m.HasProperty("_Color") ? m.GetColor("_Color") : m.HasProperty("_BaseColor") ? m.GetColor("_BaseColor") : Color.white),
                emissionColor = Emission(m),
            });
            return index;
        }

        static float[] Rgba(Color c) => new[] { Mathf.Clamp01(c.r), Mathf.Clamp01(c.g), Mathf.Clamp01(c.b), Mathf.Clamp01(c.a) };

        static int Cull(Material m)
        {
            foreach (string p in new[] { "_Cull", "_CullMode", "_Culling" })
                if (m.HasProperty(p)) return Mathf.Clamp(Mathf.RoundToInt(m.GetFloat(p)), 0, 2);
            return 2;
        }

        static int Mode(Material m)
        {
            string shader = m.shader != null ? m.shader.name.ToLowerInvariant() : "";
            if (shader.Contains("liltoon"))
            {
                if (shader.Contains("transparent")) return 2;
                if (shader.Contains("cutout")) return 1;
            }
            return m.renderQueue >= 2501 ? 2 : m.renderQueue >= (int)RenderQueue.AlphaTest ? 1 : 0;
        }

        static bool EmissionOn(Material m)
        {
            if (m.HasProperty("_EnableEmission")) return m.GetFloat("_EnableEmission") > 0;
            if (m.HasProperty("_UseEmission")) return m.GetFloat("_UseEmission") > 0;
            return m.IsKeywordEnabled("_EMISSION");
        }

        /// <summary>The tint, with its strength (HDR brightness times the shader's own slider) in the fourth place.</summary>
        static float[] Emission(Material m)
        {
            if (!EmissionOn(m) || !m.HasProperty("_EmissionColor")) return new[] { 1f, 1f, 1f, 1f };
            var c = m.GetColor("_EmissionColor");
            float bright = Mathf.Max(1, c.maxColorComponent), strength = m.HasProperty("_EmissionStrength") ? m.GetFloat("_EmissionStrength") : 1;
            return new[] { c.r / bright, c.g / bright, c.b / bright, Mathf.Min(bright * strength, 20) };
        }

        // ------------------------------------------------------------------ textures

        static void AddTextures(AviZipWriter zip, ModelManifest manifest, ModelManifest.Mat info, Material m, Dictionary<Texture, int> known, EssentialsSave save, ref int layers)
        {
            var shader = m.shader;
            if (shader == null) return;
            var roles = new Dictionary<string, string>();
            foreach (string role in Roles.Props.Keys)
            {
                string p = Roles.Props[role].FirstOrDefault(x => m.HasProperty(x) && m.GetTexture(x) is Texture2D);
                if (p != null) roles[p] = role;
            }
            if (!EmissionOn(m)) foreach (string p in Roles.Props["emission"]) roles.Remove(p); // assigned but switched off
            for (int i = 0; i < shader.GetPropertyCount(); i++)
            {
                if (shader.GetPropertyType(i) != ShaderPropertyType.Texture || shader.GetPropertyTextureDimension(i) != TextureDimension.Tex2D) continue;
                string prop = shader.GetPropertyName(i);
                var tex = m.GetTexture(prop);
                if (tex == null || !(tex is Texture2D || tex is RenderTexture)) continue;
                string role = roles.TryGetValue(prop, out var r) ? r : "data";
                Vector2 scale = m.GetTextureScale(prop), offset = m.GetTextureOffset(prop);
                var saved = save?.Take(m, prop, tex);
                if (saved != null && AddSaved(zip, manifest, saved, save, tex, tex.name, role) is int own && own >= 0)
                {
                    // Its own texture entry: in the painter, every material has its own layers even where the image is shared.
                    layers += manifest.textures[own].layers.Count;
                    info.hidden |= saved.hidden;
                    info.textures.Add(new ModelManifest.MatTex { prop = prop, role = role, tex = own, st = new[] { scale.x, scale.y, offset.x, offset.y } });
                    continue;
                }
                if (!known.TryGetValue(tex, out int index))
                {
                    index = AddTexture(zip, manifest, tex, role);
                    known[tex] = index;
                }
                if (index < 0) continue;
                if (role != "data" && manifest.textures[index].role == "data") manifest.textures[index].role = role;
                info.textures.Add(new ModelManifest.MatTex { prop = prop, role = role, tex = index, st = new[] { scale.x, scale.y, offset.x, offset.y } });
            }
            // Painted there, but not on the avatar yet, like a new emission map.
            foreach (var saved in save?.Rest(m) ?? new List<EssentialsSave.Set>())
            {
                string role = Roles.Props.FirstOrDefault(r => r.Value.Contains(saved.property)).Key ?? "data";
                if (role != "data" && info.textures.Any(t => t.role == role)) role = "data";
                int index = AddSaved(zip, manifest, saved, save, null, m.name + saved.property, role);
                if (index < 0) continue;
                layers += manifest.textures[index].layers.Count;
                info.textures.Add(new ModelManifest.MatTex { prop = saved.property, role = role, tex = index, st = new[] { 1f, 1f, 0f, 0f } });
            }
        }

        /// <summary>Writes a saved layer stack. Returns -1 when nothing in it can be used, so the plain texture goes instead.</summary>
        static int AddSaved(AviZipWriter zip, ModelManifest manifest, EssentialsSave.Set saved, EssentialsSave save, Texture tex, string name, string role)
        {
            int index = manifest.textures.Count;
            var stack = save.Layers(saved, out byte[] image);
            if (stack.Count == 0) return -1;
            var info = new ModelManifest.Tex
            {
                file = $"textures/{index}_{Avatars.Safe(name)}.png", name = name, role = role, width = saved.width, height = saved.height,
                guid = tex != null ? Avatars.IdOf(tex).guid : "", path = tex != null ? AssetDatabase.GetAssetPath(tex) ?? "" : "",
                srgb = role != "normal" && (tex == null || !(AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(tex)) is TextureImporter t) || (t.sRGBTexture && t.textureType != TextureImporterType.NormalMap)),
                layers = new List<ModelManifest.Layer>(),
            };
            zip.Add(info.file, image, false);
            for (int i = 0; i < stack.Count; i++)
            {
                var (layer, pixels, mask) = stack[i];
                if (pixels != null) zip.Add(layer.file = $"layers/{index}_{i}.png", pixels, false);
                if (mask != null) zip.Add(layer.mask = $"layers/{index}_{i}_mask.png", mask, false);
                info.layers.Add(layer);
            }
            manifest.textures.Add(info);
            return index;
        }

        static int AddTexture(AviZipWriter zip, ModelManifest manifest, Texture tex, string role)
        {
            string path = AssetDatabase.GetAssetPath(tex) ?? "";
            if (path.StartsWith("Library/") || path.StartsWith("Resources/unity_builtin")) return -1;
            var importer = AssetImporter.GetAtPath(path) as TextureImporter;
            byte[] bytes = null;
            string ext = ".png";
            string file = importer != null ? FileUtil.GetPhysicalPath(path) : ""; // package files can live elsewhere
            if (importer != null && File.Exists(file))
            {
                byte[] raw = null;
                string own = Path.GetExtension(path).ToLowerInvariant();
                if (own == ".png" || own == ".jpg" || own == ".jpeg") raw = File.ReadAllBytes(file);
                if (raw != null && raw.Length > 8 && raw[0] == 0x89 && raw[1] == 'P') bytes = raw;
                else if (raw != null && raw.Length > 8 && raw[0] == 0xFF && raw[1] == 0xD8) { bytes = raw; ext = ".jpg"; }
                else bytes = Convert(file, importer);
            }
            if (bytes == null) bytes = ReadBack(tex, importer != null && !importer.sRGBTexture);
            if (bytes == null) return -1;
            int index = manifest.textures.Count;
            var info = new ModelManifest.Tex
            {
                file = $"textures/{index}_{Avatars.Safe(tex.name)}{ext}", name = tex.name, guid = Avatars.IdOf(tex).guid, path = path, role = role,
                srgb = importer == null || (importer.sRGBTexture && importer.textureType != TextureImporterType.NormalMap),
            };
            zip.Add(info.file, bytes, false);
            manifest.textures.Add(info);
            return index;
        }

        /// <summary>PSD, TGA, TIFF and so on as PNG: a temporary copy is imported uncompressed at the file's own size.</summary>
        static byte[] Convert(string file, TextureImporter source)
        {
            if (!AssetDatabase.IsValidFolder(k_Temp)) AssetDatabase.CreateFolder("Assets", "AviCreatorTemp");
            string temp = AssetDatabase.GenerateUniqueAssetPath(k_Temp + "/texture" + Path.GetExtension(file));
            File.Copy(file, temp, true);
            try
            {
                bool srgb = source.sRGBTexture && source.textureType != TextureImporterType.NormalMap;
                ImportSetup.Set(temp, t =>
                {
                    t.textureType = TextureImporterType.Default;
                    t.sRGBTexture = srgb;
                    t.isReadable = true;
                    t.mipmapEnabled = false;
                    t.npotScale = TextureImporterNPOTScale.None;
                    t.textureCompression = TextureImporterCompression.Uncompressed;
                    t.maxTextureSize = 16384;
                    t.alphaIsTransparency = false;
                });
                AssetDatabase.ImportAsset(temp, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate);
                var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(temp);
                return tex != null && tex.isReadable ? tex.EncodeToPNG() : null;
            }
            finally
            {
                ImportSetup.Clear(temp);
                AssetDatabase.DeleteAsset(temp);
            }
        }

        /// <summary>A texture without a source image (generated, embedded, rendered), read back through the GPU.</summary>
        static byte[] ReadBack(Texture tex, bool linear)
        {
            var rt = RenderTexture.GetTemporary(tex.width, tex.height, 0, RenderTextureFormat.ARGB32, linear ? RenderTextureReadWrite.Linear : RenderTextureReadWrite.sRGB);
            var previous = RenderTexture.active;
            var copy = new Texture2D(tex.width, tex.height, TextureFormat.RGBA32, false, linear);
            try
            {
                Graphics.Blit(tex, rt);
                RenderTexture.active = rt;
                copy.ReadPixels(new Rect(0, 0, tex.width, tex.height), 0, 0);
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
    }

    /// <summary>Import settings applied while a file is imported for the first time, so it is only compressed once.</summary>
    class ImportSetup : AssetPostprocessor
    {
        static readonly Dictionary<string, Action<TextureImporter>> s_Setup = new Dictionary<string, Action<TextureImporter>>();

        public static void Set(string path, Action<TextureImporter> setup) => s_Setup[path] = setup;
        public static void Clear(string path) => s_Setup.Remove(path);

        void OnPreprocessTexture()
        {
            if (s_Setup.TryGetValue(assetPath, out var setup)) setup((TextureImporter)assetImporter);
        }
    }
}
