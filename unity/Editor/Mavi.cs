using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace MobileAviCreator
{
    /// <summary>
    /// What a .mavi file holds, and the helpers both directions share.
    ///
    /// Unity to phone:
    ///   manifest.json          for Unity only: which avatar, materials and textures the file came from
    ///   scene.bin              for the phone: textures, materials and meshes (see SendToPhone.WriteScene)
    ///   textures/{i}.{ext}     each texture's picture, or its bottom layer when it has layers
    ///   layers/info.txt        one line per layer, bottom first: 1 visible, 0 hidden
    ///   layers/{k}_{i}.png     layer k (1 and up) of texture i
    ///   builder.txt            meshes made on the phone earlier, so they come back to the builder
    /// Phone to Unity, added to the same file:
    ///   paint/textures.txt     per painted texture t: "sent material changed" (sent -1: a color-only material)
    ///   paint/info.txt         one line per layer: 1 visible, 0 hidden
    ///   paint/{t}.png          texture t as it looks, every visible layer combined
    ///   paint/{k}_{t}.png      layer k of texture t, when anything is on it
    ///   builder.txt            the builder's meshes: "o", "v x y z", "f a b c ..."
    /// Positions are in the avatar root's space with x negated and triangles reversed, which is how the phone's
    /// right-handed coordinates line up with Unity's left-handed ones.
    /// </summary>
    static class Mavi
    {
        public const int Version = 1;
        public const int SceneVersion = 2;  // 2: materials carry their cull mode
        public const string Extension = "mavi";
        public const string OutputRoot = "Assets/Mobile Avi Creator";
        public const string PhoneMeshesName = "Phone Meshes";

        [Serializable]
        public class Manifest
        {
            public int version = Version;
            public string avatarId;
            public string avatarName;
            public List<MaterialInfo> materials = new List<MaterialInfo>();
            public List<TextureInfo> textures = new List<TextureInfo>();
        }

        [Serializable]
        public class MaterialInfo
        {
            public string id;        // GlobalObjectId of the material asset
            public string name;
            public string property;  // the shader property that holds its base color texture, empty for none
        }

        [Serializable]
        public class TextureInfo
        {
            public string id;        // GlobalObjectId of the texture asset
            public string name;
            public List<int> materials = new List<int>();
        }

        /// <summary>The texture property that holds a material's base color.</summary>
        public static string MainTextureProperty(Material m)
        {
            var shader = m != null ? m.shader : null;
            if (shader == null) return null;
            int count = shader.GetPropertyCount();
            for (int i = 0; i < count; i++)
                if (shader.GetPropertyType(i) == ShaderPropertyType.Texture &&
                    (shader.GetPropertyFlags(i) & ShaderPropertyFlags.MainTexture) != 0)
                    return shader.GetPropertyName(i);
            if (m.HasProperty("_MainTex")) return "_MainTex";
            if (m.HasProperty("_BaseMap")) return "_BaseMap";
            for (int i = 0; i < count; i++)
                if (shader.GetPropertyType(i) == ShaderPropertyType.Texture &&
                    shader.GetPropertyTextureDimension(i) == TextureDimension.Tex2D)
                    return shader.GetPropertyName(i);
            return null;
        }

        /// <summary>The avatar a selection belongs to: the nearest parent with a VRChat avatar descriptor, else the top object.</summary>
        public static GameObject AvatarOf(GameObject go)
        {
            if (go == null) return null;
            for (var t = go.transform; t != null; t = t.parent)
                if (t.GetComponent("VRCAvatarDescriptor") != null) return t.gameObject;
            return go.transform.root.gameObject;
        }

        public static string Safe(string name)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) name = name.Replace(c, '_');
            name = name.Trim().TrimEnd('.');
            return string.IsNullOrEmpty(name) ? "Avatar" : name;
        }

        /// <summary>Where received files for an avatar go, created on demand.</summary>
        public static string OutputFolder(string avatarName, string sub = null)
        {
            string path = OutputRoot + "/" + Safe(avatarName) + (sub != null ? "/" + sub : "");
            EnsureFolder(path);
            return path;
        }

        public static void EnsureFolder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            string parent = Path.GetDirectoryName(path)?.Replace('\\', '/');
            if (!string.IsNullOrEmpty(parent)) EnsureFolder(parent);
            AssetDatabase.CreateFolder(parent, Path.GetFileName(path));
        }

        /// <summary>A painted texture keeps its layers here, hidden from Unity by the ~.</summary>
        public static string LayersFolder(string texturePath) =>
            Path.Combine(Path.GetDirectoryName(texturePath) ?? "",
                Path.GetFileNameWithoutExtension(texturePath) + ".layers~").Replace('\\', '/');

        /// <summary>The builder's meshes as the phone last sent them, kept so they go back to the phone's builder.</summary>
        public static string BuilderTextPath(string avatarName) => OutputRoot + "/" + Safe(avatarName) + "/builder.txt~";

        public static string Id(UnityEngine.Object o) => GlobalObjectId.GetGlobalObjectIdSlow(o).ToString();

        public static T Resolve<T>(string id) where T : UnityEngine.Object
        {
            if (string.IsNullOrEmpty(id) || !GlobalObjectId.TryParse(id, out var gid)) return null;
            return GlobalObjectId.GlobalObjectIdentifierToObjectSlow(gid) as T;
        }

        public static IEnumerable<Renderer> Renderers(GameObject avatar) =>
            avatar.GetComponentsInChildren<Renderer>(true).Where(r => r is SkinnedMeshRenderer || r is MeshRenderer);
    }
}
