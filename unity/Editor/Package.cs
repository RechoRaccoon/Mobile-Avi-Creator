using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace AviCreator
{
    // The two manifests, field for field as web/js/io.js reads and writes them.

    [Serializable] public class AvatarInfo { public string name; }
    [Serializable] public class Slot { public string path; public int slot; }

    [Serializable]
    public class ModelManifest
    {
        [Serializable] public class MeshInfo { public string file = "mesh.bin"; public int vertexCount, indexCount; }
        [Serializable] public class Obj { public string name, path; public bool active; }
        [Serializable] public class Submesh { public int @object, material, start, count; }
        [Serializable] public class Tex { public string file, name, guid, path, role; public bool srgb; public int width, height; public List<Layer> layers; }

        /// <summary>A layer painted in Avi Creator Essentials, bottom first. kind: base (the texture file itself), paint, fill or adjust.</summary>
        [Serializable]
        public class Layer
        {
            public string name, kind, file, mask;
            public bool visible, maskOn, clip, flip;
            public float opacity;
            public int blend, mode;
            public float[] color, hsl;
            public Adjust adjust;
        }

        [Serializable] public class Adjust { public float[] srcMean, srcStd, refMean, refStd, srcHist, refHist; public bool refValid; }

        [Serializable] public class MatTex { public string prop, role; public int tex; public float[] st; }

        [Serializable]
        public class Mat
        {
            public string name, guid, path, fileId, shader;
            public int cull, mode;
            public bool hidden;
            public float cutoff;
            public float[] color, emissionColor;
            public List<Slot> slots = new List<Slot>();
            public List<MatTex> textures = new List<MatTex>();
        }

        public string app = "avi-creator";
        public int version = 1;
        public string name;
        public AvatarInfo avatar;
        public MeshInfo mesh = new MeshInfo();
        public List<Obj> objects = new List<Obj>();
        public List<Submesh> submeshes = new List<Submesh>();
        public List<Tex> textures = new List<Tex>();
        public List<Mat> materials = new List<Mat>();
    }

    [Serializable]
    public class TextureManifest
    {
        [Serializable] public class Tex { public string id, file, name, guid, path, role; public bool edited, isNew, srgb; public int width, height; }
        [Serializable] public class MatTex { public string prop, role, tex; public float[] st; }
        [Serializable] public class Mat { public string name, guid, path, fileId, shader; public List<Slot> slots; public List<MatTex> textures; }

        public string app, kind, name;
        public int version;
        public List<Tex> textures;
        public List<Mat> materials;
    }

    /// <summary>What a shader's texture property is for, by the names VRChat's common shaders use.</summary>
    public static class Roles
    {
        public static readonly Dictionary<string, string[]> Props = new Dictionary<string, string[]>
        {
            ["color"] = new[] { "_MainTex", "_BaseMap", "_BaseColorMap", "_Albedo", "_Diffuse" },
            ["emission"] = new[] { "_EmissionMap", "_EmissionTex", "_EmissiveMap" },
            ["normal"] = new[] { "_BumpMap", "_NormalMap" },
            ["metallic"] = new[] { "_MetallicGlossMap", "_MetallicMap" },
            ["occlusion"] = new[] { "_OcclusionMap" },
        };

        /// <summary>The property that plays each role on this material: the first of the known names that its shader has.</summary>
        public static string Find(Material m, string role) =>
            role != null && Props.TryGetValue(role, out var names) ? names.FirstOrDefault(m.HasProperty) : null;
    }

    public static class Avatars
    {
        /// <summary>The avatar an object belongs to: the parent with a VRChat descriptor, or else the topmost one.</summary>
        public static GameObject Of(GameObject go)
        {
            if (go == null) return null;
            for (var t = go.transform; t != null; t = t.parent)
                if (t.GetComponent("VRCAvatarDescriptor") != null) return t.gameObject;
            return go.transform.root.gameObject;
        }

        public static IEnumerable<(Renderer renderer, Mesh mesh)> Meshes(GameObject avatar)
        {
            foreach (var r in avatar.GetComponentsInChildren<Renderer>(true))
            {
                Mesh mesh = null;
                if (r is SkinnedMeshRenderer s) mesh = s.sharedMesh;
                else if (r is MeshRenderer && r.TryGetComponent(out MeshFilter f)) mesh = f.sharedMesh;
                if (mesh != null) yield return (r, mesh);
            }
        }

        public static string PathOf(Transform t, GameObject avatar) => AnimationUtility.CalculateTransformPath(t, avatar.transform);

        public static string Safe(string name)
        {
            foreach (char c in Path.GetInvalidFileNameChars().Concat(new[] { '\\', ':', '*', '?', '"', '<', '>', '|' })) name = name.Replace(c, '_');
            name = name.Trim().TrimEnd('.');
            return name.Length == 0 ? "Avatar" : name;
        }

        /// <summary>GUID and local id of an asset; both empty for objects that only live in the scene.</summary>
        public static (string guid, string id) IdOf(UnityEngine.Object o) =>
            o != null && AssetDatabase.TryGetGUIDAndLocalFileIdentifier(o, out string guid, out long id) ? (guid, id.ToString()) : ("", "");
    }
}
