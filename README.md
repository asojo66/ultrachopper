# UltraChopper

Sampler que repite un trozo de un sample tan rápido que se convierte en una nota. Funciona como instrumento VST3 (Windows y macOS), Audio Unit (macOS) y programa independiente.

## Cómo se usa

1. Arrastra un archivo de audio a la ventana, o usa **Load sample...**. El audio se guarda dentro del proyecto del DAW (los archivos de más de 32 MB se guardan solo como ruta). Se cargan hasta 5 minutos. **Default sample** recupera el sonido de escape que trae el plugin.
2. Elige la ventana que se repite arrastrando sus bordes o su centro sobre la onda. Rueda: zoom. Doble clic: alterna entre la ventana y el sample completo. La parte roja es la que llega a sonar.
3. Toca notas.

| Sección | Control | Qué hace |
|---|---|---|
| Repeat | Pitch from | **Note**: la nota del piano roll fija la frecuencia. **Manual**: la fija la perilla Freq, y las notas solo disparan el sonido. **Sync**: la fija el tempo del proyecto; las notas también solo disparan. |
| | Repeats | **Cut**: cada repetición corta la anterior. **Overlap**: las repeticiones suenan encimadas (hasta 32). **Fit**: la ventana completa se comprime en cada repetición. |
| | Freq | De 0,5 a 5000 Hz. Se puede escribir un número (`220`, `1.5k`) o una nota (`A2`, con A4 = 440 Hz). |
| | Every | En Sync, cada cuánto se repite: de 8 compases a 1/2048. Las figuras muy cortas ya suenan como una nota. |
| | Feel, Multiply | En Sync, tresillo o puntillo, y cuántas veces más rápido (x1 a x16). Por ejemplo, 1/4 con x5 da quintillos. |
| | BPM, Project BPM | En Sync, con **Project BPM** se sigue el tempo del proyecto. Al desactivarlo, la perilla BPM fija uno propio (de 20 a 400). |
| | Lock to grid | En Sync, las repeticiones siguen la posición de la canción, empiece donde empiece la nota. |
| | Tune, Fine | Transposición de las notas. |
| Window | Start, Length | La ventana, también automatizable. |
| | Fade | Suaviza los bordes de cada repetición: bajo es áspero, alto es redondo. |
| | Formant | Velocidad del contenido: cambia el color sin cambiar la nota. No actúa en Fit. |
| Play | Voices | **Poly** (16 voces), **Mono** o **Legato** (no reinicia la envolvente en notas ligadas). |
| | Glide, Time | Portamento: apagado, solo entre notas solapadas o siempre. |
| | Bend, MPE | Rango del pitch bend, y expresión por nota. |
| Vibrato | Rate, Depth, Fade in | Vibrato permanente y cuánto tarda en aparecer. |
| | Wheel | Vibrato que añade la rueda de modulación o el aftertouch. |

MIDI: pitch bend (y su rango por RPN 0), aftertouch, MPE, y los CC 1 (modulación), 5, 65 y 84 (portamento), 7 (volumen), 10 (panorama), 11 (expresión), 64 (sustain) y 74 (formante, en MPE).

**FL Studio:** las notas *slide* y *portamento* del piano roll solo funcionan con los instrumentos propios de FL. Para deslizar entre notas aquí, usa Voices = Legato, Glide = Legato y solapa las notas.

**Sync:** normalmente la primera repetición suena con la nota, y las demás siguen el tempo a partir de ahí, incluidos sus cambios.

Con **Lock to grid**, las repeticiones corren sin parar al compás del proyecto y las notas solo dejan oírlas. Si una nota empieza a mitad de una repetición, se oye desde ese punto. Actúa mientras el proyecto está sonando, y entretanto el pitch bend y el vibrato no tienen efecto. Con un BPM propio, la rejilla se cuenta desde el inicio de la canción.

El programa independiente no tiene proyecto: con Project BPM usa 120, así que desactívalo para elegir otro tempo.

## Compilar

Hace falta CMake 3.22 o posterior y Visual Studio 2022 (Windows) o Xcode (macOS). JUCE se descarga solo.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --parallel 4
```

Los resultados quedan en `build/UltraChopper_artefacts/Release`. Para instalar el VST3, copia la carpeta `UltraChopper.vst3` a:

- Windows: `C:\Program Files\Common Files\VST3`
- macOS: `~/Library/Audio/Plug-Ins/VST3` (y el `.component` a `~/Library/Audio/Plug-Ins/Components`)

### Publicar una versión

GitHub Actions (`.github/workflows/build.yml`) compila, prueba y valida cada push en Windows y macOS. Para publicar una versión:

1. Cambia el número en la línea `project(UltraChopper VERSION ...)` de `CMakeLists.txt` y súbelo.
2. Crea la etiqueta con ese mismo número y súbela:

```
git tag v0.1.0
git push origin v0.1.0
```

Si todo pasa en los dos sistemas, aparece una *release* con un zip para cada uno. Una etiqueta como `v0.2.0-beta1` se publica como versión preliminar. El texto de instalación está en `.github/release-notes.md`.

## Código

- `src/dsp`: el motor de sonido, sin dependencias. `ChopOscillator` hace las repeticiones y `Engine` las notas y el MIDI.
- `src/Parameters`: la lista de parámetros. Sus ids se guardan en los proyectos: no deben cambiar.
- `src/PluginProcessor`: une el motor con el DAW, carga samples y guarda el estado.
- `src/Layout.h`: la posición de cada cosa en la ventana. La usan tanto la interfaz como las imágenes.
- `src/Theme`: colores, tipografías y dibujo de los controles.
- `src/Decor`: lo que se mueve de la moto: velocímetro, cadena, ojos de la calavera y fuego de los escapes.
- `src/WaveformView`, `src/PluginEditor`: la interfaz.

### Las imágenes

La moto, la bandera, el águila y los controles son imágenes de `assets/art`, generadas por `tools/ArtRenderer.cpp`, un pequeño trazador de rayos. Solo hay que volver a generarlas si cambia ese archivo o `src/Layout.h`:

```
cmake -S . -B build -DULTRACHOPPER_BUILD_ART_RENDERER=ON
cmake --build build --config Release --target ArtRenderer
build/ArtRenderer_artefacts/Release/ArtRenderer assets/art 2 40
```

Tarda varios minutos. Los números son los píxeles por unidad y las muestras por píxel. Para una prueba rápida basta con 2 muestras y otra carpeta.

## Licencia

UltraChopper se distribuye bajo la [GNU AGPLv3](LICENSE), igual que JUCE 9, con el que está hecho.

Las tipografías Barlow Condensed (la de los controles) y New Rocker (la del logotipo, ya dibujado en las imágenes) están en `assets/fonts` y usan la SIL Open Font License.
