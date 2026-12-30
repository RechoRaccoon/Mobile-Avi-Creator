using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace AviCreator
{
    /// <summary>
    /// An avatar's project saved by the painter of Avi Creator Essentials: a folder next to Assets with project.json and a PNG per
    /// layer. It is only read. The files are enough for everything but placed images, which that plugin is asked to draw.
    /// </summary>
    public sealed class EssentialsSave
    {
        // Field for field as the painter's ProjectIO writes them; what isn't needed here is left out.
        [Serializable] public class Project { public string avatarName, savedAt; public bool isTemplate; public List<Set> sets = new List<Set>(); }

        [Serializable]
        public class Set
        {
            public string materialGuid, materialName, rendererPath, property, mirrorSource;
            public long materialLocalId;
            public int materialSlot, width, height;
            public bool mirrorFlip = true, hidden;
            public List<Layer> layers = new List<Layer>();
        }

        [Serializable]
        public class Layer
        {
            public string id, name, contentFile, maskFile;
            public int kind, blend, adjMode;
            public bool visible = true, maskEnabled = true, clipBelow = true, refValid;
            public float opacity = 1, hue, saturation, lightness;
            public Color fillColor = Color.white, adjColor = Color.white;
            public Vector4 srcMean, srcStd, refMean, refStd;
            public float[] srcHist, refHist;
        }

        const int Paint = 0, Fill = 1, Image = 2, Adjustment = 3;

        public DateTime When { get; private set; }
        public readonly List<string> Skipped = new List<string>();

        readonly GameObject m_Avatar;
        readonly string m_Folder;
        readonly Project m_Project;
        readonly List<Set> m_Left;
        Dictionary<string, byte[]> m_Images;

        EssentialsSave(GameObject avatar, string folder, Project project, DateTime when)
        {
            m_Avatar = avatar;
            m_Folder = folder;
            m_Project = project;
            m_Left = new List<Set>(project.sets);
            When = when;
        }

        /// <summary>The newest project saved for this avatar; its automatic recovery copy only when it was never saved.</summary>
        public static EssentialsSave Find(GameObject avatar)
        {
            if (avatar == null) return null;
            string root = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "AviCreatorEssentialsProjects");
            return Newest(root, avatar) ?? Newest(Path.Combine(root, "_Recovery"), avatar);
        }

        static EssentialsSave Newest(string root, GameObject avatar)
        {
            EssentialsSave best = null;
            if (!Directory.Exists(root)) return null;
            foreach (string folder in Directory.GetDirectories(root))
            {
                string file = Path.Combine(folder, "project.json");
                if (!File.Exists(file)) continue;
                try
                {
                    var project = JsonUtility.FromJson<Project>(File.ReadAllText(file));
                    if (project == null || project.isTemplate || project.avatarName != avatar.name || project.sets.Count == 0) continue;
                    if (!DateTime.TryParse(project.savedAt, out var when)) when = File.GetLastWriteTime(file);
                    if (best == null || when > best.When) best = new EssentialsSave(avatar, folder, project, when);
                }
                catch (Exception e) when (e is IOException || e is ArgumentException || e is UnauthorizedAccessException)
                {
                    Debug.LogWarning("Avi Creator: couldn't read " + file + ". " + e.Message);
                }
            }
            return best;
        }

        // ------------------------------------------------------------------ which material

        /// <summary>The layers saved for a texture, once. Null when there are none, or when the texture came back from the phone after that save.</summary>
        public Set Take(Material m, string property, Texture current)
        {
            var set = m_Left.FirstOrDefault(s => s.property == property && MaterialOf(s) == m);
            if (set == null) return null;
            m_Left.Remove(set);
            string path = AssetDatabase.GetAssetPath(current) ?? "";
            if (path.StartsWith(Importer.Root + "/") && File.Exists(path) && File.GetLastWriteTime(path) > When) return null;
            return set;
        }

        /// <summary>The layers saved for textures this material doesn't have yet.</summary>
        public List<Set> Rest(Material m)
        {
            var rest = m_Left.Where(s => MaterialOf(s) == m && m.HasProperty(s.property) && m.GetTexture(s.property) == null).ToList();
            m_Left.RemoveAll(rest.Contains);
            return rest;
        }

        readonly Dictionary<Set, Material> m_Materials = new Dictionary<Set, Material>();

        /// <summary>The same asset; or what is in that slot now, such as the painted copy made when baking; or one of the same name.</summary>
        Material MaterialOf(Set s)
        {
            if (m_Materials.TryGetValue(s, out var known)) return known;
            var renderers = Avatars.Meshes(m_Avatar).Select(x => x.renderer).ToList();
            var all = renderers.SelectMany(r => r.sharedMaterials).Where(m => m != null).Distinct().ToList();
            var found = string.IsNullOrEmpty(s.materialGuid) ? null : all.FirstOrDefault(m => Avatars.IdOf(m) == (s.materialGuid, s.materialLocalId.ToString()));
            if (found == null)
            {
                var slots = renderers.FirstOrDefault(r => Avatars.PathOf(r.transform, m_Avatar) == s.rendererPath)?.sharedMaterials;
                if (slots != null && s.materialSlot >= 0 && s.materialSlot < slots.Length) found = slots[s.materialSlot];
            }
            if (found == null) found = all.FirstOrDefault(m => m.name == s.materialName);
            return m_Materials[s] = found;
        }

        // ------------------------------------------------------------------ layers

        /// <summary>The layers of a set, bottom first, with their pixels and masks as PNG. image is the picture the stack stands on.</summary>
        public List<(ModelManifest.Layer layer, byte[] pixels, byte[] mask)> Layers(Set set, out byte[] image)
        {
            var result = new List<(ModelManifest.Layer, byte[], byte[])>();
            image = null;
            // A live mirror shows another material's layers, turned around.
            var from = set;
            bool flip = false;
            for (int i = 0; i < 8 && !string.IsNullOrEmpty(from.mirrorSource); i++)
            {
                var source = m_Project.sets.FirstOrDefault(s => s.materialName + "|" + s.property == from.mirrorSource);
                if (source == null || source == set) break;
                flip ^= from.mirrorFlip;
                from = source;
            }
            foreach (var l in from.layers)
            {
                byte[] pixels = l.kind == Paint ? Read(l.contentFile) : l.kind == Image ? Drawn(l.id) : null;
                if (pixels == null && (l.kind == Paint || l.kind == Image))
                {
                    Skipped.Add(from.materialName + ": " + l.name);
                    continue;
                }
                byte[] mask = Read(l.maskFile);
                bool bottom = result.Count == 0 && l.kind == Paint && l.visible && l.opacity >= 1 && l.blend == 0 && mask == null;
                result.Add((new ModelManifest.Layer
                {
                    name = l.name, kind = bottom ? "base" : l.kind == Fill ? "fill" : l.kind == Adjustment ? "adjust" : "paint",
                    visible = l.visible, opacity = l.opacity, blend = l.blend, maskOn = l.maskEnabled, flip = flip,
                    clip = l.clipBelow, mode = l.adjMode, hsl = new[] { l.hue, l.saturation, l.lightness },
                    color = Rgba(l.kind == Adjustment ? l.adjColor : l.fillColor),
                    adjust = l.kind != Adjustment ? null : new ModelManifest.Adjust
                    {
                        srcMean = Four(l.srcMean), srcStd = Four(l.srcStd), refMean = Four(l.refMean), refStd = Four(l.refStd),
                        refValid = l.refValid, srcHist = l.srcHist, refHist = l.refHist,
                    },
                }, bottom ? null : pixels, mask));
                if (image == null) image = pixels;
            }
            if (image == null) image = Blank(set.width, set.height);
            return result;
        }

        static float[] Rgba(Color c) => new[] { c.r, c.g, c.b, c.a };
        static float[] Four(Vector4 v) => new[] { v.x, v.y, v.z, v.w };

        byte[] Read(string file)
        {
            if (string.IsNullOrEmpty(file)) return null;
            string path = Path.Combine(m_Folder, Path.GetFileName(file));
            return File.Exists(path) ? File.ReadAllBytes(path) : null;
        }

        static byte[] Blank(int width, int height)
        {
            var t = new Texture2D(Mathf.Clamp(width, 16, 8192), Mathf.Clamp(height, 16, 8192), TextureFormat.RGBA32, false);
            try
            {
                t.SetPixels32(new Color32[t.width * t.height]);
                return t.EncodeToPNG();
            }
            finally { UnityEngine.Object.DestroyImmediate(t); }
        }

        // ------------------------------------------------------------------ placed images

        byte[] Drawn(string id)
        {
            if (m_Images == null)
            {
                m_Images = new Dictionary<string, byte[]>();
                try { Draw(m_Images); }
                catch (Exception e) { Debug.LogWarning("Avi Creator: couldn't draw the image layers. " + (e.InnerException ?? e)); }
            }
            return id != null && m_Images.TryGetValue(id, out var png) ? png : null;
        }

        const BindingFlags k_Any = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Instance;

        /// <summary>
        /// Image and text layers are saved as a picture and where it goes. Avi Creator Essentials opens the project in the background
        /// and draws them onto the textures itself. It is found by name, so this plugin works without it.
        /// </summary>
        void Draw(Dictionary<string, byte[]> images)
        {
            const string ns = "AviCreatorEssentials.";
            var plugin = AppDomain.CurrentDomain.GetAssemblies().FirstOrDefault(a => a.GetType(ns + "ProjectIO") != null);
            if (plugin == null) return;
            Type session = plugin.GetType(ns + "APSession", true), io = plugin.GetType(ns + "ProjectIO", true), util = plugin.GetType(ns + "APUtil", true);
            var current = session.GetProperty("Current", k_Any);
            object open = current.GetValue(null); // the painter's own window may be open; it stays the current one
            object mine = null;
            try
            {
                mine = session.GetMethod("Create", k_Any).Invoke(null, new[]
                {
                    m_Avatar, Activator.CreateInstance(plugin.GetType(ns + "ViewSettings", true)), Activator.CreateInstance(plugin.GetType(ns + "BrushSettings", true)),
                });
                io.GetMethod("Load", k_Any).Invoke(null, new[] { mine, m_Folder });
                var encode = util.GetMethod("EncodePNG", k_Any);
                foreach (object set in (System.Collections.IEnumerable)session.GetField("sets", k_Any).GetValue(mine))
                    foreach (object layer in (System.Collections.IEnumerable)set.GetType().GetField("layers", k_Any).GetValue(set))
                    {
                        var type = layer.GetType();
                        if (Convert.ToInt32(type.GetField("kind", k_Any).GetValue(layer)) != Image) continue;
                        var content = type.GetField("content", k_Any).GetValue(layer) as RenderTexture;
                        if (content != null) images[(string)type.GetField("id", k_Any).GetValue(layer)] = (byte[])encode.Invoke(null, new object[] { content, false });
                    }
            }
            finally
            {
                (mine as IDisposable)?.Dispose();
                current.SetValue(null, open);
                EditorUtility.ClearProgressBar();
            }
        }
    }
}
