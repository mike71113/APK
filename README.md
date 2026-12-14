# Glassbound VR

A small, original Android VR arena prototype. It uses stereoscopic side-by-side
rendering and the phone's rotation sensor, so it is designed for a phone-based
VR viewer. The game has three white-world arenas: floating air platforms,
buoyant water platforms, and a pipe-lined sewer. Black stick-figure player and
pickup items contrast with translucent red glass-like enemies that burst into
shards when struck.

## Controls

- Turn your head to look and aim; recenter by restarting the app while facing
  forward.
- Drag on the left half of the screen to move.
- Tap the right half to punch or swing a collected item.
- Walk near a black pickup to collect it.
- Clear the wave to move to the next arena.

## Build

Open this project in Android Studio and build the `app` debug variant, or run
`gradle assembleDebug` with Android SDK platform 35 installed. The APK is
`app/build/outputs/apk/debug/app-debug.apk`. The GitHub Actions workflow also
builds the APK and uploads it as an artifact.

This is an early prototype; use a phone-compatible VR viewer and keep play
sessions seated or in a clear area.
