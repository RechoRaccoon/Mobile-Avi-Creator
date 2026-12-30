# Avi Creator

Texture painting for VRChat avatars on Android.

- **App and plugin:** https://rechoraccoon.github.io/Mobile-Avi-Creator/

1. In Unity, open **Tools > Avi Creator**, pick the avatar and press **Export**. Get the zip onto the phone.
2. In the app, tap **Import avatar** and paint.
3. Tap **Export for Unity** in the menu, get the zip back to the PC, and press **Import** in the same Unity window.

| Folder | |
| --- | --- |
| `web/` | The app: plain ES modules and WebGL 2, no build step. Open it through any local web server. |
| `android/` | The Android shell around it. |
| `unity/` | The VCC plugin. A new version is published when `unity/package.json` gets a new version number. |
| `tools/test/` | `node tools/test/run.js [suite]` drives the app with real touches in Chromium; `android.js` does so on a device. |
