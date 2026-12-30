using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace AviCreator
{
    /// <summary>
    /// Puts a texture zip from the phone onto an avatar: painted textures go to Assets/Avi Creator/&lt;avatar&gt; and are
    /// assigned to the materials and properties they were painted on. Material changes are one Undo step.
    /// </summary>
    public static class Importer
    {
        public const string Root = "Assets/Avi Creator";

        public struct Result { public int textures, materials; public List<string> missing; }

        public static Result Import(string zipPath, GameObject avatar, bool copyMaterials)
        {
            using (var zip = new AviZipReader(zipPath))
            {
                string at = zip.Names.FirstOrDefault(n => n == "manifest.json" || n.EndsWith("/manifest.json"));
                var manifest = at != null ? JsonUtility.FromJson<TextureManifest>(Encoding.UTF8.GetString(zip.Get(at))) : null;
                if (manifest == null || manifest.app != "avi-creator" || manifest.kind != "textures")
                    throw new InvalidDataException("This is not a texture zip from the Avi Creator app.");
                if (manifest.version > 1) throw new InvalidDataException("This zip needs a newer version of the plugin.");

                Undo.IncrementCurrentGroup();
                Undo.SetCurrentGroupName("Import from Avi Creator");
                int group = Undo.GetCurrentGroup();
                try
                {
                    var written = WriteTextures(zip, at.Substring(0, at.Length - "manifest.json".Length), manifest, avatar);
                    var result = Assign(manifest, avatar, written, copyMaterials);
                    AssetDatabase.SaveAssets();
                    return result;
                }
                finally
                {
                    Undo.CollapseUndoOperations(group);
                    EditorUtility.ClearProgressBar();
                }
            }
        }

        // ------------------------------------------------------------------ textures

        static Dictionary<string, Texture2D> WriteTextures(AviZipReader zip, string root, TextureManifest manifest, GameObject avatar)
        {
            string folder = Folder(Avatars.Safe(avatar.name));
            var written = new Dictionary<string, Texture2D>();
            for (int i = 0; i < manifest.textures.Count; i++)
            {
                var t = manifest.textures[i];
                string source = string.IsNullOrEmpty(t.guid) ? "" : AssetDatabase.GUIDToAssetPath(t.guid);
                bool known = source != "" && AssetImporter.GetAtPath(source) != null;
                if (!t.edited && !t.isNew && known) continue; // untouched, and still in the project
                byte[] bytes = zip.Get(root + t.file);
                if (bytes == null) continue;
                EditorUtility.DisplayProgressBar("Avi Creator", t.name, (float)i / manifest.textures.Count);

                // Painting the same texture again replaces the earlier result; the original file is never written to.
                string path = folder + "/" + Avatars.Safe(Path.GetFileName(t.file));
                bool fresh = !File.Exists(path);
                File.WriteAllBytes(path, bytes);
                var original = known && source != path ? AssetImporter.GetAtPath(source) as TextureImporter : null;
                if (fresh) ImportSetup.Set(path, importer => Configure(importer, original, t));
                try { AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport | ImportAssetOptions.ForceUpdate); }
                finally { ImportSetup.Clear(path); }
                var tex = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
                if (tex != null) written[t.id] = tex;
            }
            return written;
        }

        static string Folder(string name)
        {
            if (!AssetDatabase.IsValidFolder(Root)) AssetDatabase.CreateFolder("Assets", "Avi Creator");
            string path = Root + "/" + name;
            if (!AssetDatabase.IsValidFolder(path)) AssetDatabase.CreateFolder(Root, name);
            return path;
        }

        /// <summary>The settings of the texture it replaces, or good ones for its role when it is new.</summary>
        static void Configure(TextureImporter importer, TextureImporter original, TextureManifest.Tex t)
        {
            if (original != null)
            {
                var settings = new TextureImporterSettings();
                original.ReadTextureSettings(settings);
                importer.SetTextureSettings(settings);
                importer.maxTextureSize = original.maxTextureSize;
                importer.textureCompression = original.textureCompression;
                importer.crunchedCompression = original.crunchedCompression;
                importer.compressionQuality = original.compressionQuality;
                foreach (string platform in new[] { "Standalone", "Android", "iPhone" })
                {
                    var p = original.GetPlatformTextureSettings(platform);
                    if (p.overridden) importer.SetPlatformTextureSettings(p);
                }
                return;
            }
            importer.textureType = t.role == "normal" ? TextureImporterType.NormalMap : TextureImporterType.Default;
            importer.sRGBTexture = t.srgb && t.role != "normal";
            importer.alphaIsTransparency = t.role == "color";
            importer.mipmapEnabled = true;
            importer.streamingMipmaps = true; // VRChat asks for it on every avatar texture
            importer.textureCompression = TextureImporterCompression.CompressedHQ;
            importer.maxTextureSize = Mathf.Clamp(Mathf.NextPowerOfTwo(Mathf.Max(t.width, t.height)), 32, 8192);
        }

        // ------------------------------------------------------------------ materials

        static Result Assign(TextureManifest manifest, GameObject avatar, Dictionary<string, Texture2D> written, bool copyMaterials)
        {
            var renderers = Avatars.Meshes(avatar).Select(m => m.renderer).ToList();
            var result = new Result { textures = written.Count, missing = new List<string>() };
            foreach (var info in manifest.materials)
            {
                var todo = info.textures.Where(t => written.ContainsKey(t.tex)).ToList();
                if (todo.Count == 0) continue;
                var targets = Find(info, avatar, renderers);
                if (targets.Count == 0) { result.missing.Add(info.name); continue; }
                foreach (var found in targets)
                {
                    var m = Editable(found, avatar, renderers, copyMaterials);
                    Undo.RecordObject(m, "Import from Avi Creator");
                    foreach (var t in todo)
                        if (!Set(m, t, written[t.tex])) result.missing.Add(info.name + " " + (string.IsNullOrEmpty(t.prop) ? t.role : t.prop));
                    EditorUtility.SetDirty(m);
                    result.materials++;
                }
            }
            return result;
        }

        /// <summary>The avatar's material the zip means: the same asset, else the one in the same slot, else one of the same name.</summary>
        static List<Material> Find(TextureManifest.Mat info, GameObject avatar, List<Renderer> renderers)
        {
            var all = renderers.SelectMany(r => r.sharedMaterials).Where(m => m != null).Distinct().ToList();
            if (!string.IsNullOrEmpty(info.guid))
            {
                var same = all.FirstOrDefault(m => Avatars.IdOf(m) == (info.guid, info.fileId));
                if (same != null) return new List<Material> { same };
            }
            var inSlot = new List<Material>();
            foreach (var s in info.slots ?? new List<Slot>())
                foreach (var r in renderers.Where(r => Avatars.PathOf(r.transform, avatar) == s.path))
                {
                    var mats = r.sharedMaterials;
                    if (s.slot < mats.Length && mats[s.slot] != null && !inSlot.Contains(mats[s.slot])) inSlot.Add(mats[s.slot]);
                }
            // A slot can hold another outfit's material by now; when one has the right name, it is the better match.
            var named = (inSlot.Count > 0 ? inSlot : all).Where(m => Plain(m.name) == Plain(info.name)).ToList();
            return named.Count > 0 ? named : inSlot;
        }

        static string Plain(string name) => name.Replace(" (Instance)", "").Trim().ToLowerInvariant();

        /// <summary>The material itself, or a copy put in its place on this avatar when it can't or shouldn't be changed.</summary>
        static Material Editable(Material m, GameObject avatar, List<Renderer> renderers, bool copy)
        {
            string path = AssetDatabase.GetAssetPath(m), folder = Folder(Avatars.Safe(avatar.name));
            if (path.StartsWith(folder + "/")) return m;
            bool locked = path != "" && (!path.StartsWith("Assets/") || !path.EndsWith(".mat", StringComparison.OrdinalIgnoreCase));
            if (!copy && !locked) return m;

            var mine = new Material(m) { name = m.name };
            AssetDatabase.CreateAsset(mine, AssetDatabase.GenerateUniqueAssetPath(folder + "/" + Avatars.Safe(m.name) + ".mat"));
            foreach (var r in renderers)
            {
                var mats = r.sharedMaterials;
                if (!mats.Contains(m)) continue;
                Undo.RecordObject(r, "Import from Avi Creator");
                r.sharedMaterials = mats.Select(x => x == m ? mine : x).ToArray();
                EditorUtility.SetDirty(r);
                PrefabUtility.RecordPrefabInstancePropertyModifications(r);
            }
            return mine;
        }

        static string Property(Material m, TextureManifest.MatTex t) =>
            !string.IsNullOrEmpty(t.prop) && m.HasProperty(t.prop) ? t.prop : Roles.Find(m, t.role);

        static bool Set(Material m, TextureManifest.MatTex t, Texture2D tex)
        {
            string prop = Property(m, t);
            // A locked Poiyomi material has lost the settings it didn't use, emission among them.
            bool locked = m.shader != null && m.shader.name.StartsWith("Hidden/Locked/");
            if (locked && (prop == null || (t.role == "emission" && m.GetTexture(prop) == null)) && Unlock(m)) prop = Property(m, t);
            if (prop == null) return false;

            bool empty = m.GetTexture(prop) == null;
            m.SetTexture(prop, tex);
            if (empty && t.st != null && t.st.Length == 4)
            {
                m.SetTextureScale(prop, new Vector2(t.st[0], t.st[1]));
                m.SetTextureOffset(prop, new Vector2(t.st[2], t.st[3]));
            }
            switch (t.role)
            {
                case "emission": EnableEmission(m); break;
                case "normal":
                    m.EnableKeyword("_NORMALMAP");
                    if (m.HasProperty("_UseBumpMap")) m.SetFloat("_UseBumpMap", 1);
                    if (m.HasProperty("_BumpScale") && Mathf.Approximately(m.GetFloat("_BumpScale"), 0)) m.SetFloat("_BumpScale", 1);
                    break;
                case "metallic": m.EnableKeyword("_METALLICGLOSSMAP"); break;
            }
            return true;
        }

        /// <summary>Switches emission on the way Standard, Poiyomi and lilToon each expect it.</summary>
        static void EnableEmission(Material m)
        {
            bool was = m.HasProperty("_EnableEmission") ? m.GetFloat("_EnableEmission") > 0
                : m.HasProperty("_UseEmission") ? m.GetFloat("_UseEmission") > 0 : m.IsKeywordEnabled("_EMISSION");
            m.EnableKeyword("_EMISSION");
            m.globalIlluminationFlags &= ~MaterialGlobalIlluminationFlags.EmissiveIsBlack;
            if (m.HasProperty("_EnableEmission")) m.SetFloat("_EnableEmission", 1);
            if (m.HasProperty("_UseEmission")) m.SetFloat("_UseEmission", 1);
            if (m.HasProperty("_EmissionColor") && (!was || m.GetColor("_EmissionColor").maxColorComponent <= 0)) m.SetColor("_EmissionColor", Color.white);
            if (m.HasProperty("_EmissionStrength") && (!was || m.GetFloat("_EmissionStrength") <= 0)) m.SetFloat("_EmissionStrength", 1);
            if (m.HasProperty("_EmissionBlend") && m.GetFloat("_EmissionBlend") <= 0) m.SetFloat("_EmissionBlend", 1);
        }

        /// <summary>Asks Poiyomi's own optimizer to unlock a material. It is found by name, so the plugin works without it.</summary>
        static bool Unlock(Material m)
        {
            foreach (var a in AppDomain.CurrentDomain.GetAssemblies())
            {
                var type = a.GetType("Thry.ThryEditor.ShaderOptimizer") ?? a.GetType("Thry.ShaderOptimizer");
                if (type == null) continue;
                foreach (string name in new[] { "UnlockMaterials", "SetLockedForAllMaterials" })
                    foreach (var method in type.GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static).Where(x => x.Name == name))
                    {
                        var p = method.GetParameters();
                        if (p.Length == 0 || !p[0].ParameterType.IsAssignableFrom(typeof(Material[]))) continue;
                        var args = new object[p.Length];
                        args[0] = new[] { m };
                        for (int i = 1; i < p.Length; i++)
                            args[i] = p[i].HasDefaultValue ? p[i].DefaultValue : p[i].ParameterType.IsValueType ? Activator.CreateInstance(p[i].ParameterType) : null;
                        try
                        {
                            method.Invoke(null, args);
                            if (!m.shader.name.StartsWith("Hidden/Locked/")) return true;
                        }
                        catch (Exception e)
                        {
                            Debug.LogWarning("Avi Creator: couldn't unlock " + m.name + ". " + (e.InnerException ?? e).Message, m);
                        }
                    }
            }
            return false;
        }
    }
}
