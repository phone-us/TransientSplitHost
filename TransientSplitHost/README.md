# Transient Split Host (VST3, Windows)

Ein VST3-Effekt, der das Signal in **Attack** und **Sustain** aufteilt. Jeder Pfad läuft durch eine
Kette aus bis zu **4 beliebigen VST3-Effekten aus deinem eigenen Bestand**. Danach werden beide Pfade
wieder zusammengemischt.

Das Prinzip ähnelt Quantum von Wavesfactory, ist aber ein eigenständiger Nachbau mit eigener Erkennung
und ohne Quantum-Code, -Effekte oder -Oberfläche.

## Bauen

**Variante A: GitHub (ohne lokale Toolchain)**
1. Ordner als neues GitHub-Repository hochladen.
2. Tab *Actions* -> Workflow "Build VST3 (Windows)" läuft automatisch.
3. Unter dem Lauf bei *Artifacts* `TransientSplitHost-VST3` herunterladen.
4. Den Ordner `Transient Split Host.vst3` nach `C:\Program Files\Common Files\VST3\` kopieren.

**Variante B: lokal**
Voraussetzungen: Visual Studio 2022 (Workload "Desktopentwicklung mit C++"), CMake, Git.

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```
Ergebnis: `build/TransientSplitHost_artefacts/Release/VST3/Transient Split Host.vst3`

JUCE wird beim ersten Konfigurieren automatisch geladen (Internet nötig).

## Bedienung

1. Plugin in der DAW auf eine Spur laden.
2. **Plugins scannen / verwalten...** -> Optionen -> nach VST3-Plugins suchen. Die Liste wird gespeichert
   (`%APPDATA%\TransientSplitHost\pluginlist.xml`), das Scannen ist nur einmal nötig.
3. In einem Slot **+ Effekt-Plugin wählen...** anklicken und ein Plugin auswählen. Klick auf den Namen
   öffnet dessen Fenster, **Bypass** und **X** schalten ab bzw. entfernen.
4. Regler:
   - **Attack / Sustain**: Pegel der beiden Pfade (nach den Effekten)
   - **Sensitivity**: wie empfindlich Transienten erkannt werden
   - **Attack Length**: Länge des als Attack behandelten Bereichs (1-200 ms)
   - **Mix / Output**: Dry/Wet und Ausgangspegel
   - **Solo Attack / Solo Sustain**: Pfade einzeln abhören, um die Erkennung einzustellen

Sind alle Effekte aus und beide Pegel auf 0 dB, entspricht der Ausgang dem Eingang
(Attack + Sustain = Original).

## Bekannte Grenzen

- Nur Stereo. Gehostet werden nur Effekte (keine Instrumente), Sidechain-Eingänge der Plugins bleiben aus.
- Die Erkennung (zwei Hüllkurvenfolger, Differenz in dB) ist deutlich einfacher als bei Quantum.
- Latenz gehosteter Plugins wird ausgeglichen. Ändert sich die Latenz beim Bypass, muss die DAW sie neu übernehmen.
- Das Scannen läuft im Prozess der DAW. Ein abstürzendes Plugin kann dabei die DAW mitreißen.
  Für große Bestände zuerst in einer stabilen Umgebung scannen (z. B. in einer leeren DAW-Session).
- Der Quellcode wurde nicht kompiliert oder getestet. Kleine Compilerfehler können vorkommen.

## Lizenz

JUCE steht unter AGPLv3 oder einer kommerziellen Lizenz. Wenn du das fertige Plugin weitergibst,
musst du eine der beiden Bedingungen erfüllen. Für den privaten Gebrauch ist das unkritisch.
