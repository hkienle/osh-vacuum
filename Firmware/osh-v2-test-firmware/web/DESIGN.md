# osh-v2-test – Gestaltung der Oberfläche

Ein Prüfwerkzeug für die Werkbank. Es soll sich anfühlen wie ein gutes Messgerät, nicht wie ein Admin-Dashboard:
ruhig, dicht, präzise, mit einer klaren Beziehung zwischen Bildschirm und Platine auf dem Tisch.

## Leitideen

1. **Die Platine ist die Navigation.** Links steht die echte Main PCB V2 als Grafik (Umriss und Bauteilpositionen aus
   KiCad, `src/board/geometry.ts`). Jeder Stecker ist anklickbar und zeigt seinen Zustand direkt an der Stelle, an der
   man auf dem Tisch das Kabel einsteckt. Status-LEDs D2/D23/D28 leuchten mit, Taster SW50–52 leuchten beim Drücken.
2. **Das Wichtigste scrollt nie weg.** Kopfzeile mit Messwerten, Fehleranzeige und NOT-AUS, die Schalterleiste unter
   der Platine und eine offene Prüffrage sind immer sichtbar.
3. **Prüfen im Kontext.** Jede Komponente hat ihren Prüfen-Knopf im eigenen Inspektor. Läuft der Platinen-Check,
   wird die gerade geprüfte Komponente auf der Platine markiert. Fragen erscheinen eingedockt, nicht als Overlay über den Werten,
   und lassen sich mit J / N beantworten.
4. **Zahlen sind die Hauptsache.** Große, leichte Ziffern in einer Monospace-Schrift, Einheit klein daneben, feste Breite.
   Keine Kartenwüste, sondern gruppierte Messwertlisten.
5. **Farbe bedeutet etwas.** Neutraler Grund, ein Akzent für Auswahl und „an“, Grün/Gelb/Rot nur für Zustände
   (ok / Warnung / Fehler). Kupfer nur in der Platinengrafik.

## Aufbau (1440 × 900, ohne Seiten-Scroll)

```
┌──────────────────────────────────────────────────────────────────────────────────────────────┐
│ ● USB  OSH-V2-1A2B  fw 0.2.0 │ 24,41 V  3,59 A  87,8 W  ▮▮▮▮▯ 78 %  38 °C │ Fault ○  ◐  NOT-AUS │
├──────────────────────────────────────────────────────────────────────────────────────────────┤
│  Platine · Abläufe · Bestückung                                                                │
├──────────────────────────────┬───────────────────────────────────────────────────────────────┤
│                              │  Inspektor der Auswahl                                           │
│    PCB-Grafik (≈ 4,5 px/mm)  │  Kopf: Name, Ref, Pinbelegung als Mini-Tabelle, Prüfen, Ergebnis │
│    Stecker mit Beschriftung  │  Bedienung (kompakt, eine Zeile pro Parameter)                   │
│    außen, Zustand farbig     │  Live-Kurve(n)                                                   │
│                              │  ohne Auswahl: Gesamtansicht als dichte Messwertliste            │
│  ──────────────────────────  │                                                                  │
│  Schalter: 3V3 5V MOT BRUSH STAT (Leiste)                                                        │
├──────────────────────────────┴───────────────────────────────────────────────────────────────┤
│ Log / Prüflauf (Leiste, aufklappbar)                                                            │
└──────────────────────────────────────────────────────────────────────────────────────────────┘
```

## Visuelle Sprache

- **Themen:** dunkel als Standard (Werkbank, Oszi-Optik), hell gleichwertig. Tokens in `:root`.
  Dunkel: Grund `#0e1012`, Flächen `#15181b` / `#1b1f23`, Linien `#262b31`, Text `#e6e9ec` / gedämpft `#8b949e`.
  Hell: Grund `#f4f5f6`, Flächen `#ffffff`, Linien `#e3e6e9`, Text `#15181b` / gedämpft `#6b737c`.
- **Farben:** Akzent Cyan `#3fb6ff` (Auswahl, „an“), ok `#3fb950`, Warnung `#d6a03a`, Fehler `#f2555a`.
  Platine: Lötstopp Anthrazit-Grün `#1d2a24`, Kupfer `#c98a4b`, Bestückungsdruck `#cfd6d2`.
- **Schrift:** Inter für UI (13 px, Labels 11 px versal mit Sperrung), JetBrains Mono für Zahlen und Netznamen
  (lokal eingebunden, kein Internet an der Werkbank).
- **Raster:** 8 px, Zeilenhöhe 28 px, Radius 6 px, 1 px Haarlinien, keine Schatten außer für die eingedockte Frage.
- **Bedienelemente:** kleine Pill-Schalter, Segment-Schalter, Zahlenfelder mit Scrub (ziehen), dünne Slider.
  Gefährliche Schalter (MOT, BRUSH) mit Bestätigung durch kurzes Halten oder zweiten Klick, wenn ein Akku erkannt ist.
- **Kurven:** uPlot, 1,5 px Linien, Fläche mit leichtem Verlauf, nur horizontale Hilfslinien.

## Platinenbild (Stand 30.11.)

Statt einer gezeichneten Grafik zeigt die Mitte das **echte Rendering der Platine** von oben:
`src/board/board-top.webp`, mit KiCad erzeugt und exakt auf den Umriss zugeschnitten (68 × 90 mm, siehe `RENDER` in
`geometry.ts`). Klickflächen, Zustandsrahmen, LED-Glühen und Leistungspfad liegen als SVG darüber, im selben mm-Raster.
Die Beschriftung des Bestückungsdrucks (NTC, LED, TRIG, MAIN (15A), BATTERY …) ist im Bild schon da; der UI-Layer
ergänzt nur Zustand und Werte als kleine Marken direkt am Stecker, ohne lange Führungslinien.

Neu erzeugen:
`kicad-cli pcb render --side top --width 1800 --height 2200 --quality high --background transparent -o top.png OSH_Vacuum_V2.kicad_pcb`,
dann auf die deckende Fläche zuschneiden (Alpha > 200) und als WebP speichern. Die bestellte Platine hat **schwarzen Lötstopp**
und weißen Bestückungsdruck; das Projekt hat keine Stackup-Farben, daher vor dem Rendern in einer Kopie der `.kicad_pcb`
bei „Top/Bottom Solder Mask“ `(color "Black")` und bei „Top Silk Screen“ `(color "White")` eintragen.

## Aufbau, überarbeitet: Platine in der Mitte

```
┌ Kopfzeile: Verbindung · Platine · Platine/Abläufe/Bestückung · Messwerte · Fault · NOT-AUS ───────────────┐
├──────────────────┬──────────────────────────────────┬─────────────────────────────────────────────────┤
│ Live (≈ 320 px)  │  Platinenbild, so groß wie die   │  Inspektor der Auswahl (≈ 540 px)                 │
│ Energie          │  Höhe erlaubt, zentriert         │  ohne Auswahl: Hinweis „Stecker anklicken“ plus   │
│ Motor            │  Marken an den Steckern          │  die zuletzt benutzten Komponenten               │
│ Eingänge         │                                  │                                                  │
│ Temperaturen     │                                  │                                                  │
│ Geräte           │                                  │                                                  │
│ Schalter (5)     │                                  │                                                  │
├──────────────────┴──────────────────────────────────┴─────────────────────────────────────────────────┤
│ Log / Prüflauf                                                                                          │
└─────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

Die linke Spalte ersetzt die frühere Gesamtansicht: dichte Messwertliste mit Sparklines, jede Zeile klickbar
(öffnet den Inspektor und markiert den Stecker), unten die Schalterleiste vertikal oder als 5er-Raster.

## Platinengrafik (gezeichnet, nur noch als Fallback)

- SVG im mm-Raster (`viewBox="0 0 68 90"`), Umriss aus `OUTLINE`, Bauteile aus `PARTS`.
- Stecker: Rechteck in Steckerfarbe (PH weiß, XT60 gelb, Qwiic schwarz, Klemme grün), Beschriftung außerhalb
  des Umrisses mit Führungslinie; Zustand als Rand/Glühen: aus = gedämpft, aktiv = Akzent, Fehler = Rot,
  Gerät gefunden = Grün-Punkt mit Anzahl (Qwiic).
- Leistungspfad J10 → F10 → R100 → Q20 → J20 und R100 → Q24 → J22 als Kupferbahn; fließt Strom, läuft eine dezente
  Animation entlang des Pfads (Geschwindigkeit nach Strom), Stromwert als Label an der Bahn.
- ESP32-Modul, INA237, Buck als ruhige Flächen mit Bezeichnung; nicht klickbare Teile dezent.
- Hover: Bauteil hebt sich hervor, Tooltip mit Ref, Netz, Pins. Klick: Inspektor.

## Inspektoren (rechts)

| Auswahl | Inhalt |
|---|---|
| nichts | Gesamtansicht: Energie, Motor, Eingänge, Temperaturen, Bus/Geräte als dichte Listen mit Sparklines |
| J10 Akku | V, A, W, Ah, Wh, Zellspannung, Ladestand, Min/Max, Überstromgrenze, Alarmtest, Kurve V/A |
| J20 Motor / J61 Motorsignal | Modus, Sollwert, Drehzahl, Strom, J61-Pegel, Frames; Kurve Strom + rpm |
| J22 Bürste | Schalter, langsame PWM, Strom |
| J60 LED | Pixelreihe in Echtfarbe (klickbar), Muster, Helligkeit, Anzahl |
| J50–J52 / SW50–52 / SW2 | Taster live, Zähler, Prellzähler |
| J53 NTC | °C, Ω, Zustand, B/R25 |
| Qwiic J62–J65 | Bus, Scan, Liste der Geräte mit Live-Werten; Klick auf ein Gerät → Gerätesicht |
| J40 | Belegung, Loopback-Test |
| ESP32 | System, Flash/PSRAM, Reset, Sleep, Funk |

## Abläufe und Extensions

- **Abläufe:** links Liste der Abläufe, rechts der gewählte. Der Platinen-Check zeigt eine kompakte Prüfliste nach
  Komponente gruppiert (Punkt, Name, Ergebnis, Dauer) und daneben die Platine mit Markierung der laufenden Komponente.
- **Extensions** (früher „Bestückung“): oben fixe Kopfzeile mit Zählern (eingetragen · antworten · Probleme ·
  nicht übernommen) und Übernehmen. Links die eingetragenen Qwiic-Geräte als Zeilen, mit PCA9546 nach Hauptbus und
  K0–K3 gruppiert: Statusleiste links (grün antwortet, rot fehlt/Konflikt, violett neu), Symbol je Typ, Name + eine
  Zeile Funktion, Adafruit-Nummer als Link zur Herstellerseite, Adresse, Kanal, Live-Wert, Status, Prüfen / Live / ×.
  Probleme stehen als rote Zeile direkt unter dem Gerät, mit Schnellkorrektur („auf 0x31“, „auf K1“). Darunter
  Bus-Scan mit Adressleiste und „gefunden, nicht eingetragen“, dann „Ohne I2C“ (J60, J53, J10, J20/J61, J22, JP60) als
  Zeilen mit Steckerreferenz, Einstellung und Live-Wert. Rechts der Katalog (Suche, Gruppen, Adafruit-Link, +),
  passive Teile (Hub 5625, Breakout 5961, Level Booster 5649) nur zur Referenz.
