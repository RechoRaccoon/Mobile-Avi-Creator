using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace AviCreator
{
    public class AviCreatorWindow : EditorWindow
    {
        const string k_Folder = "AviCreator.Folder", k_Copy = "AviCreator.CopyMaterials";

        [SerializeField] GameObject m_Avatar;

        [MenuItem("Tools/Avi Creator")]
        static void Open()
        {
            var w = GetWindow<AviCreatorWindow>("Avi Creator");
            w.minSize = new Vector2(220, 104);
        }

        void OnEnable() => Follow();
        void OnSelectionChange() { Follow(); Repaint(); }

        void Follow()
        {
            var go = Selection.activeGameObject;
            if (go != null && Avatars.Meshes(Avatars.Of(go)).Any()) m_Avatar = Avatars.Of(go);
        }

        static string LastFolder
        {
            get => EditorPrefs.GetString(k_Folder, "");
            set => EditorPrefs.SetString(k_Folder, value);
        }

        void OnGUI()
        {
            GUILayout.Space(6);
            m_Avatar = (GameObject)EditorGUILayout.ObjectField(m_Avatar, typeof(GameObject), true);
            using (new EditorGUI.DisabledScope(m_Avatar == null))
            using (new EditorGUILayout.HorizontalScope())
            {
                if (GUILayout.Button("Export", GUILayout.Height(32))) EditorApplication.delayCall += Export;
                if (GUILayout.Button("Import", GUILayout.Height(32))) EditorApplication.delayCall += () => Import(null);
            }
            EditorPrefs.SetBool(k_Copy, EditorGUILayout.ToggleLeft(new GUIContent("Copy materials", "Import onto copies, so other avatars keep the originals"), EditorPrefs.GetBool(k_Copy, false)));
            Drop();
        }

        /// <summary>A zip dropped anywhere on the window is imported.</summary>
        void Drop()
        {
            var e = Event.current;
            if (e.type != EventType.DragUpdated && e.type != EventType.DragPerform) return;
            string zip = DragAndDrop.paths.FirstOrDefault(p => p.EndsWith(".zip", StringComparison.OrdinalIgnoreCase));
            if (zip == null || m_Avatar == null) return;
            DragAndDrop.visualMode = DragAndDropVisualMode.Copy;
            if (e.type == EventType.DragPerform)
            {
                DragAndDrop.AcceptDrag();
                EditorApplication.delayCall += () => Import(zip);
            }
            e.Use();
        }

        void Export()
        {
            string path = EditorUtility.SaveFilePanel("Export avatar", LastFolder, Avatars.Safe(m_Avatar.name) + ".zip", "zip");
            if (string.IsNullOrEmpty(path)) return;
            LastFolder = Path.GetDirectoryName(path);
            Run(() =>
            {
                Exporter.Export(m_Avatar, path);
                EditorUtility.RevealInFinder(path);
                ShowNotification(new GUIContent("Exported"));
            });
        }

        void Import(string path)
        {
            if (path == null) path = EditorUtility.OpenFilePanel("Import textures", LastFolder, "zip");
            if (string.IsNullOrEmpty(path)) return;
            LastFolder = Path.GetDirectoryName(path);
            Run(() =>
            {
                var r = Importer.Import(path, m_Avatar, EditorPrefs.GetBool(k_Copy, false));
                ShowNotification(new GUIContent($"{r.textures} textures, {r.materials} materials"));
                if (r.missing.Count > 0) EditorUtility.DisplayDialog("Avi Creator", "No place found on this avatar for:\n" + string.Join("\n", r.missing), "OK");
            });
        }

        static void Run(Action action)
        {
            try { action(); }
            catch (OperationCanceledException) { }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorUtility.DisplayDialog("Avi Creator", e.Message, "OK");
            }
        }
    }
}
