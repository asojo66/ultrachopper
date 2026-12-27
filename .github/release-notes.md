## Installation

**Windows** (64-bit): unzip `UltraChopper-…-Windows.zip` and copy the `UltraChopper.vst3` folder to `C:\Program Files\Common Files\VST3`. `UltraChopper.exe` works without a DAW.

**macOS** (12 or later, Intel and Apple Silicon): unzip `UltraChopper-…-macOS.zip` and copy:

- `UltraChopper.vst3` to `~/Library/Audio/Plug-Ins/VST3`
- `UltraChopper.component` to `~/Library/Audio/Plug-Ins/Components`

The plugin is not signed with an Apple certificate. If macOS blocks it, run this in Terminal after copying it:

```
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/UltraChopper.vst3 ~/Library/Audio/Plug-Ins/Components/UltraChopper.component
```

Then rescan the plugins in your DAW.
