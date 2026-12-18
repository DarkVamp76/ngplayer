# ngPlayer for Android (first step)

SDL2 + the same native player (OpenGL ES 3) in a Gradle project. Needs the Android SDK (platform 36, build-tools 35, NDK 28) and the SDL2 2.32 sources (not kept in git):

```
export ANDROID_HOME=$HOME/Android/Sdk SDL2_SRC=/path/to/SDL2-2.32.10
cd android && ./gradlew assembleDebug        # app/build/outputs/apk/debug/app-debug.apk (arm64-v8a, x86_64)
```

Settings go to the internal storage, the music folder is `<app folder on the shared storage>/Music`. Safe-area insets and the system file dialog (picked files are copied into that folder) are in. The media notification (foreground service, lock screen controls) is in. MIDI is left out on purpose (no MIDI on mobile). Release: `./gradlew bundleRelease` makes a signed Play bundle (app/build/outputs/bundle/release/app-release.aab) when the upload key is found (~/.config/ngbuild/android/keystore.properties or NG_KEYSTORE_PROPS); without it the bundle is unsigned. Raise versionCode in app/build.gradle for every upload.
