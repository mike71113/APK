# Glassbound VR for Meta Quest

Glassbound is an original OpenXR arena-fighting prototype for Meta Quest
headsets. It renders to the headset's stereo swapchains and tracks the headset
and Touch controllers through the Quest OpenXR runtime. The three white-world
arenas are floating air platforms, buoyant water platforms, and a pipe-lined
sewer. Black items and player hands contrast with glass-like red enemies that
burst into shards when struck.

## Controls

- Left Touch thumbstick moves relative to where you look.
- Right Touch trigger punches; aim with your head.
- Walk near a black pickup to collect it and increase melee reach.
- Clear the wave to move to the next arena.

## Build

Build the `app` debug variant in Android Studio or run `gradle assembleDebug`
with Android SDK 35, NDK 27.2.12479018, and CMake 3.22.1 installed. CMake
fetches Khronos OpenXR-SDK-Source 1.1.65 during configuration. The arm64 APK is
`app/build/outputs/apk/debug/app-debug.apk`; GitHub Actions builds and uploads
it as the `glassbound-quest-debug-apk` artifact.

Install the debug APK on a Quest 2, Quest 3/3S, or Quest Pro using a sideloading
tool such as SideQuest or ADB, then launch it from Unknown Sources. This is an
early prototype; use guardian boundaries and keep play sessions in a clear
area. The previous phone/Cardboard APK is retained as
`dist/GlassboundVR-Phone.apk`.
