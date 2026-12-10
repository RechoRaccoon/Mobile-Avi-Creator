using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace MobileAviCreator
{
    /// <summary>Tools > Mobile Avi Creator: the avatar, Send to Phone and Receive from Phone.</summary>
    public sealed class PhoneWindow : EditorWindow
    {
        GameObject m_Avatar;

        [MenuItem("Tools/Mobile Avi Creator")]
        static void Open()
        {
            var w = GetWindow<PhoneWindow>("Mobile Avi Creator");
            w.minSize = new Vector2(240, 84);
        }

        [MenuItem("GameObject/Mobile Avi Creator/Send to Phone", false, 40)]
        static void SendSelected() => Send(Mavi.AvatarOf(Selection.activeGameObject));

        [MenuItem("GameObject/Mobile Avi Creator/Send to Phone", true)]
        static bool CanSendSelected() => Selection.activeGameObject != null;

        [MenuItem("GameObject/Mobile Avi Creator/Receive from Phone", false, 41)]
        static void ReceiveSelected() => Receive(Selection.activeGameObject);

        void OnEnable() => OnSelectionChange();

        void OnSelectionChange()
        {
            var a = Mavi.AvatarOf(Selection.activeGameObject);
            if (a != null && a.scene.IsValid()) { m_Avatar = a; Repaint(); }
        }

        void OnGUI()
        {
            m_Avatar = (GameObject)EditorGUILayout.ObjectField(m_Avatar, typeof(GameObject), true);
            using (new EditorGUILayout.HorizontalScope())
            {
                using (new EditorGUI.DisabledScope(m_Avatar == null || !m_Avatar.scene.IsValid()))
                    if (GUILayout.Button("Send to Phone", GUILayout.Height(28))) Send(m_Avatar);
                if (GUILayout.Button("Receive from Phone", GUILayout.Height(28))) Receive(m_Avatar);
            }
        }

        static void Send(GameObject avatar)
        {
            if (avatar == null) return;
            string path = EditorUtility.SaveFilePanel("Send to Phone", LastFolder, Mavi.Safe(avatar.name), Mavi.Extension);
            if (string.IsNullOrEmpty(path)) return;
            LastFolder = Path.GetDirectoryName(path);
            try
            {
                EditorUtility.DisplayProgressBar("Send to Phone", avatar.name, 0.5f);
                SendToPhone.Export(avatar, path);
                EditorUtility.RevealInFinder(path);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorUtility.DisplayDialog("Send to Phone", e.Message, "OK");
            }
            finally { EditorUtility.ClearProgressBar(); }
        }

        static void Receive(GameObject selected)
        {
            string path = EditorUtility.OpenFilePanel("Receive from Phone", LastFolder, Mavi.Extension);
            if (string.IsNullOrEmpty(path)) return;
            LastFolder = Path.GetDirectoryName(path);
            try
            {
                EditorUtility.DisplayProgressBar("Receive from Phone", Path.GetFileName(path), 0.5f);
                ReceiveFromPhone.Apply(path, selected);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorUtility.DisplayDialog("Receive from Phone", e.Message, "OK");
            }
            finally { EditorUtility.ClearProgressBar(); }
        }

        static string LastFolder
        {
            get => EditorPrefs.GetString("MobileAviCreator.Folder", "");
            set => EditorPrefs.SetString("MobileAviCreator.Folder", value ?? "");
        }
    }
}
