using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace MobileAviCreator
{
    /// <summary>
    /// Applies a .mavi file from the phone to the avatar it was sent from: painted textures become new PNGs under
    /// Assets/Mobile Avi Creator, on copies of the materials that used them, and the phone's builder meshes become
    /// children of the avatar. Shaders, material settings and every other component stay as they are.
    /// Scene and material changes are one Undo step; the written image and mesh files stay.
    /// </summary>
    public static class ReceiveFromPhone
    {
        public static void Apply(string path, GameObject selected)
        {
            var zip = MaviZip.Load(path);
            var manifest = JsonUtility.FromJson<Mavi.Manifest>(zip.GetText("manifest.json") ?? "");
            if (manifest == null || string.IsNullOrEmpty(manifest.avatarName))
                throw new InvalidDataException("This file wasn't made by Send to Phone.");
            if (manifest.version > Mavi.Version)
                throw new InvalidDataException("This file is from a newer version. Update Mobile Avi Creator in the Creator Companion.");

            var avatar = FindAvatar(manifest, selected);
            if (avatar == null)
                throw new InvalidOperationException($"Couldn't find the avatar \"{manifest.avatarName}\". Open its scene, select it and try again.");

            var materials = manifest.materials.Select(m => Mavi.Resolve<Material>(m.id)).ToList();

            Undo.IncrementCurrentGroup();
            Undo.SetCurrentGroupName("Receive from Phone");
            int group = Undo.GetCurrentGroup();
            try
            {
                var painted = WritePaint(zip, manifest, avatar.name);

                var copies = new Dictionary<Material, Material>();
                foreach (var (texturePath, source, mats) in painted)
                {
                    CopyImportSettings(source != null ? Mavi.Resolve<Texture>(source.id) : null, texturePath);
                    var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(texturePath);
                    foreach (int m in mats)
                    {
                        var original = m >= 0 && m < materials.Count ? materials[m] : null;
                        if (original == null) continue;
                        var target = OwnMaterial(original, avatar, copies);
                        string prop = manifest.materials[m].property;
                        if (string.IsNullOrEmpty(prop)) prop = Mavi.MainTextureProperty(target);
                        if (string.IsNullOrEmpty(prop) || !target.HasProperty(prop)) continue;
                        Undo.RecordObject(target, "Receive from Phone");
                        target.SetTexture(prop, tex);
                        if (string.IsNullOrEmpty(manifest.materials[m].property) && target.HasProperty("_Color"))
                            target.color = Color.white;  // the painted texture already holds the flat color
                        EditorUtility.SetDirty(target);
                    }
                }

                ApplyBuilder(zip, avatar);
                AssetDatabase.SaveAssets();
            }
            finally
            {
                Undo.CollapseUndoOperations(group);
            }
            Selection.activeGameObject = avatar;
        }

        static GameObject FindAvatar(Mavi.Manifest manifest, GameObject selected)
        {
            var byId = Mavi.Resolve<GameObject>(manifest.avatarId);
            if (byId != null) return byId;
            var sel = Mavi.AvatarOf(selected);
            if (sel != null && sel.name == manifest.avatarName) return sel;
            var matches = new List<GameObject>();
            for (int s = 0; s < UnityEngine.SceneManagement.SceneManager.sceneCount; s++)
            {
                var scene = UnityEngine.SceneManagement.SceneManager.GetSceneAt(s);
                if (!scene.isLoaded) continue;
                matches.AddRange(scene.GetRootGameObjects().Where(g => g.name == manifest.avatarName));
            }
            return matches.Count == 1 ? matches[0] : null;
        }

        // ------------------------------------------------------------------ paint

        /// <summary>Writes every texture the phone changed, with its layers. Returns where each went and its materials.</summary>
        static List<(string, Mavi.TextureInfo, List<int>)> WritePaint(MaviZip zip, Mavi.Manifest manifest, string avatarName)
        {
            var result = new List<(string, Mavi.TextureInfo, List<int>)>();
            string list = zip.GetText("paint/textures.txt");
            if (list == null) return result;
            string layerInfo = zip.GetText("paint/info.txt") ?? "1\n";
            int layerCount = layerInfo.Split('\n').Count(l => l.Trim().Length > 0);

            var lines = list.Split('\n');
            for (int t = 0; t < lines.Length; t++)
            {
                var f = lines[t].Trim().Split(' ');
                if (f.Length < 3 || f[2] != "1") continue;
                int sent = int.Parse(f[0], CultureInfo.InvariantCulture);
                int material = int.Parse(f[1], CultureInfo.InvariantCulture);
                byte[] png = zip.Get($"paint/{t}.png");
                if (png == null) continue;

                var source = sent >= 0 && sent < manifest.textures.Count ? manifest.textures[sent] : null;
                var mats = source != null ? source.materials : new List<int> { material };
                string name = source != null ? source.name :
                    material >= 0 && material < manifest.materials.Count ? manifest.materials[material].name : "Texture " + t;

                // A texture this package made before is painted over in place, so everything using it updates.
                var existing = source != null ? Mavi.Resolve<Texture>(source.id) : null;
                string existingPath = existing != null ? AssetDatabase.GetAssetPath(existing) : null;
                string folder = Mavi.OutputFolder(avatarName, "Textures");
                string texturePath = !string.IsNullOrEmpty(existingPath) && existingPath.StartsWith(folder + "/") &&
                                     existingPath.EndsWith(".png", StringComparison.OrdinalIgnoreCase)
                    ? existingPath
                    : AssetDatabase.GenerateUniqueAssetPath(folder + "/" + Mavi.Safe(name) + ".png");
                File.WriteAllBytes(texturePath, png);
                AssetDatabase.ImportAsset(texturePath, ImportAssetOptions.ForceUpdate);

                string layers = Mavi.LayersFolder(texturePath);
                if (Directory.Exists(layers)) Directory.Delete(layers, true);
                Directory.CreateDirectory(layers);
                File.WriteAllText(Path.Combine(layers, "info.txt"), layerInfo);
                for (int k = 0; k < layerCount; k++)
                {
                    byte[] layer = zip.Get($"paint/{k}_{t}.png");
                    if (layer != null) File.WriteAllBytes(Path.Combine(layers, k + ".png"), layer);
                }
                result.Add((texturePath, source, mats));
            }
            return result;
        }

        /// <summary>A new texture keeps the import settings of the one it replaces (sRGB, size, compression...).</summary>
        static void CopyImportSettings(Texture original, string texturePath)
        {
            var dst = AssetImporter.GetAtPath(texturePath) as TextureImporter;
            if (dst == null) return;
            var src = original != null ? AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(original)) as TextureImporter : null;
            if (src == null || src == dst) return;
            var settings = new TextureImporterSettings();
            src.ReadTextureSettings(settings);
            dst.SetTextureSettings(settings);
            dst.maxTextureSize = src.maxTextureSize;
            dst.textureCompression = src.textureCompression;
            dst.crunchedCompression = src.crunchedCompression;
            dst.compressionQuality = src.compressionQuality;
            foreach (string platform in new[] { "Standalone", "Android" })
            {
                var p = src.GetPlatformTextureSettings(platform);
                if (p.overridden) dst.SetPlatformTextureSettings(p);
            }
            dst.SaveAndReimport();
        }

        /// <summary>
        /// The material to paint on: one this package made already, or a copy of the original (same shader and
        /// settings) swapped in on this avatar's renderers, so materials from packages are never changed.
        /// </summary>
        static Material OwnMaterial(Material original, GameObject avatar, Dictionary<Material, Material> copies)
        {
            string folder = Mavi.OutputFolder(avatar.name, "Materials");
            string path = AssetDatabase.GetAssetPath(original);
            if (path.StartsWith(folder + "/")) return original;
            if (copies.TryGetValue(original, out var copy)) return copy;

            copy = new Material(original) { name = original.name };
            AssetDatabase.CreateAsset(copy, AssetDatabase.GenerateUniqueAssetPath(folder + "/" + Mavi.Safe(original.name) + ".mat"));
            Undo.RegisterCreatedObjectUndo(copy, "Receive from Phone");
            copies[original] = copy;
            foreach (var r in Mavi.Renderers(avatar))
            {
                var mats = r.sharedMaterials;
                bool changed = false;
                for (int i = 0; i < mats.Length; i++)
                    if (mats[i] == original) { mats[i] = copy; changed = true; }
                if (!changed) continue;
                Undo.RecordObject(r, "Receive from Phone");
                r.sharedMaterials = mats;
            }
            return copy;
        }

        // ------------------------------------------------------------------ builder meshes

        /// <summary>
        /// The phone's builder meshes replace the avatar's "Phone Meshes" child. Each is flat shaded like on the phone.
        /// The text is kept so the next Send to Phone gives the builder its meshes back.
        /// </summary>
        static void ApplyBuilder(MaviZip zip, GameObject avatar)
        {
            string text = zip.GetText("builder.txt");
            if (text == null) return;
            var objects = ParseBuilder(text);

            var old = avatar.transform.Find(Mavi.PhoneMeshesName);
            if (old != null) Undo.DestroyObjectImmediate(old.gameObject);
            string keep = Mavi.BuilderTextPath(avatar.name);
            if (objects.Count == 0)
            {
                if (File.Exists(keep)) File.Delete(keep);
                return;
            }

            string folder = Mavi.OutputFolder(avatar.name, "Meshes");
            File.WriteAllText(keep, text);
            var container = new GameObject(Mavi.PhoneMeshesName);
            Undo.RegisterCreatedObjectUndo(container, "Receive from Phone");
            container.transform.SetParent(avatar.transform, false);
            var material = AssetDatabase.GetBuiltinExtraResource<Material>("Default-Material.mat");

            for (int i = 0; i < objects.Count; i++)
            {
                var mesh = BuildMesh(objects[i]);
                if (mesh == null) continue;
                string meshPath = $"{folder}/Phone Mesh {i + 1}.asset";
                var existing = AssetDatabase.LoadAssetAtPath<Mesh>(meshPath);
                if (existing != null)
                {
                    EditorUtility.CopySerialized(mesh, existing);
                    UnityEngine.Object.DestroyImmediate(mesh);
                    mesh = existing;
                }
                else
                {
                    mesh.name = $"Phone Mesh {i + 1}";
                    AssetDatabase.CreateAsset(mesh, meshPath);
                }
                var go = new GameObject($"Phone Mesh {i + 1}");
                go.transform.SetParent(container.transform, false);
                go.AddComponent<MeshFilter>().sharedMesh = mesh;
                go.AddComponent<MeshRenderer>().sharedMaterial = material;
            }
        }

        class BuilderObject
        {
            public List<Vector3> points = new List<Vector3>();
            public List<int[]> faces = new List<int[]>();
        }

        static List<BuilderObject> ParseBuilder(string text)
        {
            var objects = new List<BuilderObject>();
            foreach (var raw in text.Split('\n'))
            {
                var f = raw.Trim().Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                if (f.Length == 0) continue;
                if (f[0] == "o") objects.Add(new BuilderObject());
                else if (f[0] == "v" && f.Length >= 4 && objects.Count > 0)
                {
                    float x = float.Parse(f[1], CultureInfo.InvariantCulture);
                    float y = float.Parse(f[2], CultureInfo.InvariantCulture);
                    float z = float.Parse(f[3], CultureInfo.InvariantCulture);
                    objects[objects.Count - 1].points.Add(new Vector3(-x, y, z));
                }
                else if (f[0] == "f" && f.Length >= 4 && objects.Count > 0)
                {
                    var o = objects[objects.Count - 1];
                    var face = f.Skip(1).Select(s => int.Parse(s, CultureInfo.InvariantCulture))
                        .Where(i => i >= 0 && i < o.points.Count).ToArray();
                    if (face.Length >= 3) o.faces.Add(face);
                }
            }
            return objects;
        }

        /// <summary>Fans each face into triangles, reversed for Unity's winding, with its own corners so it shades flat.</summary>
        static Mesh BuildMesh(BuilderObject o)
        {
            var verts = new List<Vector3>();
            var tris = new List<int>();
            foreach (var face in o.faces)
            {
                int start = verts.Count;
                foreach (int i in face) verts.Add(o.points[i]);
                for (int k = 1; k + 1 < face.Length; k++)
                {
                    tris.Add(start);
                    tris.Add(start + k + 1);
                    tris.Add(start + k);
                }
            }
            if (tris.Count == 0) return null;
            var mesh = new Mesh();
            if (verts.Count > 65535) mesh.indexFormat = UnityEngine.Rendering.IndexFormat.UInt32;
            mesh.SetVertices(verts);
            mesh.SetTriangles(tris, 0);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }
    }
}
