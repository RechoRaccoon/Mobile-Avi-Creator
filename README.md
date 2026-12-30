# Avi Creator

Texture painting for VRChat avatars on Android.

- **App and plugin:** https://rechoraccoon.github.io/Mobile-Avi-Creator/

1. In Unity, open **Tools > Avi Creator**, pick the avatar and press **Export**. Get the zip onto the phone. If the avatar has a saved project in [Avi Creator Essentials](https://github.com/RechoRaccoon/Avi-Creator-Essentials-Unity-Plugin-Legacy), its layers come along.
2. In the app, tap **Import avatar** and paint.
3. Tap **Export for Unity** in the menu, get the zip back to the PC, and press **Import** in the same Unity window.

## Mouse and keyboard

Works upright and in landscape.

| | |
| --- | --- |
| Left / right / middle drag, wheel | Paint / orbit / pan / zoom |
| Alt + left / middle / right drag | Orbit / pan / zoom |
| Shift + click, Ctrl + Shift + click | Straight line from the last stroke, snapped to 15° |
| Ctrl + right drag, Ctrl + left drag | Size and hardness, flow and angle |
| Shift + right drag | Turn the light |
| S + left / middle / right drag | Turn / move / scale the stencil or selected reference |
| B, S | Brush, linked selection; again for the previous tool |
| 1 2 3 4 5 6 7 8, P | Brush, eraser, stencil, fill, smudge, clone, path, select, picker |
| [ ], X, D, L | Brush size, swap colours, lazy mouse, symmetry |
| F, F2 / F3, M / C, Tab | Frame, 3D / UV view, shader modes, hide the interface |
| Ctrl + Z / Y / S / D, Ctrl + Shift + E, Delete | Undo / redo / save / duplicate layer, export, delete layer or path point |
| Select tool: L, Shift + L, H, Shift + H, Alt + H, A, Alt + A | Select / deselect linked under the mouse, hide, isolate, show, all, none |

| Folder | |
| --- | --- |
| `web/` | The app: plain ES modules and WebGL 2, no build step. Open it through any local web server. |
| `android/` | The Android shell around it. |
| `unity/` | The VCC plugin. A new version is published when `unity/package.json` gets a new version number. |
| `tools/test/` | `node tools/test/run.js [suite]` drives the app with real touches in Chromium; `android.js` does so on a device. |
