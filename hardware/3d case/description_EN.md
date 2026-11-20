# Enclosure

The enclosure consists of two parts and is printed in **Wood PLA** with a **0.28 mm** layer height and a **0.55 mm** wall thickness. The encoder wheel is made of two additional parts printed in **PETG**. The lid is fastened with four **M3** screws.

The enclosure is very compact, so assembly takes a bit of force to get all the components into place.

### Components used:
- ESP32-C6 (Super Mini board)
- Encoder from a computer mouse (9 mm shaft height)
- 12×12 mm tactile button
- Mini slide switch, 2 positions, 3 pins
- 470 Ω resistor
- 470 µF, 6.3 V capacitor
- USB-C (power) breakout board with two 5.1 kΩ resistors on the CC lines so a PD power supply outputs 5 V
- KF2510 connector (2.54 mm pitch) for external wiring
- M3 screws × 4

### Layout inside the enclosure:
- Top: KF2510 wiring connector, with the mini slide switch to its right
- Middle: encoder and tactile button, with the ESP32-C6 board below them
- Bottom: USB-C board with the 5.1 kΩ resistors, the 470 Ω resistor, and the 470 µF capacitor
