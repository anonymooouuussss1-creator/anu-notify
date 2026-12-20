# Anu Notify

Sends WhatsApp / Instagram (and optional other) notifications and incoming-call alerts
to your Anu Buddy ESP32 over Bluetooth. Needs the updated firmware (NOTIF command).

## Build the APK (no coding)
1. Make a new GitHub repository and upload everything from this folder
   (the hidden `.github/workflows/build.yml` file must be included; if it is missing,
   use "Add file > Create new file", type `.github/workflows/build.yml` as the name and paste it).
2. Open the repo's **Actions** tab > **Build APK** > **Run workflow**.
3. When it turns green, open the run and download **AnuNotify-apk**. Unzip it and install app-debug.apk.

## Set up on the phone
1. Open Anu Notify and allow the Bluetooth and Phone permissions.
2. Tap "1. Allow notification access" and switch Anu Notify on.
   If Android says "Restricted setting": Settings > Apps > Anu Notify > top-right menu > Allow restricted settings, then try again.
3. Tap "4. Keep running in background" and set Anu Notify to Unrestricted / Don't optimise.
4. Tap "2. Connect to Anu Buddy", then "3. Send test message". The ESP screen should show "Anu / Test works!".
