# Stream Desk

A Twitch-only desktop app with native Qt Widgets. No webview.

- Watch public streams without signing in: enter a channel or URL and press Return or Watch. The demo, local favorites, and recently watched streams also work without an account. The watch screen puts your library on the left, native video in the middle, and chat on the right. **Cinema mode** hides both side panels.
- **Search** finds channels and categories, and accepts exact @handles and Twitch channel URLs. **Browse** opens top live streams and categories without a search term. Both use Twitch directly and require sign-in.
- Use the **Following** and **Followers** buttons in Library to open a collapsible list. The header bell opens Notifications; an unread badge shows new alerts. You can still reach those views and My Profile from the **Twitch** menu. These lists come from Twitch, not from the app’s local Favorites.
- Enable **Notifications** to get notified when a channel you follow goes live while the app is open and signed in. The first check is a silent baseline; new alerts appear in the app, with desktop banners where supported and permitted.
- Look up a channel profile and live status, save favorites locally, and join native Twitch IRC chat.
- With a [registered public Twitch application](https://dev.twitch.tv/docs/authentication/register-app/), open **Twitch account…**, approve device OAuth in the system browser. No client secret or Twitch password belongs in the app. The app renews the session automatically. On macOS the refresh token is stored in Keychain so sign-in can survive relaunch; the access token is only kept in memory. Sign out or unlink to clear the saved session.
- **Watch** starts playback on demand. The control bar has play/pause, mute/volume, fullscreen, retry, automatic reconnect, and **Jump to live**. Open the settings gear for resolution and VOD speed. The preferred quality can be set up to 2160p (4K), but playback uses only the renditions Twitch supplies. Twitch currently [does not offer 4K streaming](https://help.twitch.tv/s/article/stream-quality); the player does not upscale. Seek and speed controls are for VODs and depend on the native playback backend. The resolution display is the decoded video’s actual size. With Streamlink installed, the app uses its unofficial Twitch resolver, then buffers and decodes the result in a native Qt Multimedia video pane. No webview. Discovery does not fetch video. This may break if Twitch changes access or a stream is restricted. **Browser** stays available as a fallback.

**View → Appearance** accepts `#RRGGBB` values for background, text,
and accent, plus a 40–100% window opacity slider. Changes preview live and
save only when confirmed. **View → Show app menu bar** toggles the app menus. Use **⋯** or Cmd/Ctrl+Shift+M to restore them. On macOS this leaves the system menu bar in place.
**View → Show window title bar** separately toggles the window frame and traffic
lights. When hidden, drag the app name to move the window. Use Cmd/Ctrl+Shift+T,
the View menu, or **⋯** to restore the frame. **Tools → Pair with OP.GG Desktop** opens the installed, unmodified OP.GG app
and puts this native Twitch window on the right. It is two real app windows, not
an injected mod or webview. **Tools → Allow automatic window arrangement** lets
macOS ask for Accessibility permission so the app can place OP.GG on the left;
without it, tile OP.GG left yourself. **Exit companion mode** restores Twitch's
layout. The companion feature currently targets macOS. No Riot developer key is used.

## Going live

**Tools → Broadcast with OBS** controls OBS Studio on the same computer. In OBS,
set Twitch as the streaming service and set up your scene, video and audio.
Under **Tools → WebSocket Server Settings**, enable the server and keep
authentication on. Connect in Stream Desk using the OBS WebSocket password
(not your Twitch password or stream key). The app can check status, request a
broadcast after confirmation, and stop it. OBS keeps running if you close the
dialog or Stream Desk. Stream Desk does not capture or encode video itself.

## Build and test

Requires a C++17 toolchain, CMake, and Qt 6.5+ Widgets, Network, Multimedia, Multimedia Widgets, and WebSockets. Native Twitch watching also requires [Streamlink](https://streamlink.github.io/install.html) on PATH (Homebrew paths are also checked on macOS).

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/qt
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On macOS with Homebrew, use `$(brew --prefix qt)` as the Qt prefix and open `build/TwitchNative.app`.
The executable supports `--smoke` to verify native dashboard construction without any Twitch calls, and `--playback-probe CHANNEL` for a muted live-frame check (add `--probe-quality` to test the 720p cap, or use a VOD URL with `--probe-vod-seek` to check seeking).
The [Native builds workflow](../../actions/workflows/build.yml) builds and runs
CTest on Linux x64, Windows x64, Apple Silicon macOS, and Intel macOS. See the
latest run for results and artifacts. These checks do not verify signed-in
Twitch calls or live playback on every platform. OP.GG pairing and Keychain
session storage are macOS-only; other builds renew sessions while open.
FreeBSD is experimental and is not in this workflow.

The Linux artifact needs a compatible Qt 6.8 runtime; the Windows package
includes Qt DLLs and needs the Microsoft Visual C++ runtime. macOS bundles are
ad hoc signed, not notarized. Streamlink is installed separately. CI builds
do not embed a Twitch Client ID.

## Configure OAuth once

Register a dedicated **Public** application in the [Twitch developer console](https://dev.twitch.tv/console/apps).
For device OAuth, Twitch's guide suggests registering the redirect URL
`http://localhost:3000`; the app uses Twitch's activation page, not a local listener.

For a distributable build, configure once with
`-DTWITCH_NATIVE_CLIENT_ID=YOUR_PUBLIC_CLIENT_ID`. No client secret belongs in
this application. Viewers then use **Sign in to Twitch** and authorize in
their browser, without providing an app ID. Do not reuse another application's ID.

For a local install without a baked-in ID, run
`TwitchNative --configure-client-id YOUR_PUBLIC_CLIENT_ID` once, or enter the
ID in the account panel (saved after the first successful login).
