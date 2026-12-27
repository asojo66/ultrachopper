## Instalación

**Windows** (64 bits): descomprime `UltraChopper-…-Windows.zip` y copia la carpeta `UltraChopper.vst3` a `C:\Program Files\Common Files\VST3`. `UltraChopper.exe` funciona sin DAW.

**macOS** (12 o posterior, Intel y Apple Silicon): descomprime `UltraChopper-…-macOS.zip` y copia:

- `UltraChopper.vst3` a `~/Library/Audio/Plug-Ins/VST3`
- `UltraChopper.component` a `~/Library/Audio/Plug-Ins/Components`

El plugin no está firmado con un certificado de Apple. Si macOS lo bloquea, ejecuta esto en la Terminal después de copiarlo:

```
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/UltraChopper.vst3 ~/Library/Audio/Plug-Ins/Components/UltraChopper.component
```

Después, vuelve a buscar plugins en tu DAW.
