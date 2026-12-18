## Basic Audio Fix (BAFix) ##
BAFix is an ASI plugin for GTA San Andreas that fixes an issue where game audio remains on the previous output device or goes silent after switching audio devices in Windows.

It allows you to switch between headphones and speakers without restarting the game.
How it works
The plugin monitors the default Windows audio output device every 250 ms. When a change is detected, it recreates the DirectSound device and transfers existing audio buffers while preserving playback position, volume, and 3D audio settings.
