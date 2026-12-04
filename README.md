# True Tank (Team OffGrid)

We built True Tank in 24 hours at the Clash of Commits hackathon. It's a small fuel checker
made from an ESP32, an NE555 timer and two copper plates.

Live 3D simulation: https://truetankv2onlinesim.netlify.app

Note: this is a prototype. The limits in the code are rough values and we have not tested
it on real fuel yet (see Safety below).

## Why we made it

Petrol at some pumps gets mixed with kerosene or water, and now there's E20 as well, which
not every vehicle is rated for. You can't tell any of this by looking at it. We wanted
something cheap that gives you a quick warning before you fill up.

## How it works

The two copper plates act as a capacitor, and the liquid between them is the dielectric.
That capacitor sets the frequency of the 555 timer:

```
f = 1.44 / ((R1 + 2*R2) * C)
```

Liquids with a higher dielectric constant raise C, so the frequency goes down. Air is about
1, petrol about 2 and water about 80, so water drops the frequency a lot.

When the ESP32 starts, it reads the frequency with the probe dry and stores that as the air
baseline. After that it checks how far the frequency has dropped from the baseline:

- drop under 800 Hz: Air / Dry
- 800 to 4500 Hz: Pure Petrol
- 4500 to 12000 Hz: E20 Blend
- more than 12000 Hz: Water Detected (the dashboard shows a red alarm)

To keep the reading steady, it counts pulses 5 times, takes the middle value, smooths it,
and ignores changes smaller than 25 Hz. A DS18B20 also reads the temperature, because the
reading changes a little with temperature.

## Wiring

- NE555 pin 3 → 5V-to-3.3V voltage divider → ESP32 GPIO 4 (don't connect it directly, the
  555 output is 5 V)
- DS18B20 data → GPIO 27, with a 4.7k pull-up to 3.3 V
- 16x2 I2C LCD (address 0x27) → SDA on GPIO 21, SCL on GPIO 22
- Copper plates → timing capacitor of the 555

## Running it

1. Install the Arduino IDE with the ESP32 board package (Espressif).
2. Install these libraries: LiquidCrystal_I2C, OneWire, DallasTemperature.
3. Open `firmware/TrueTank/TrueTank.ino` and upload it to the ESP32.
4. Keep the probe dry while it boots. The LCD says "Zeroing Air..." during this.
5. Connect your phone to the Wi-Fi `TrueTank_v2` (password `12345678`).
6. Open http://192.168.4.1 in the browser. If the phone complains about no internet, stay
   connected anyway, and turn off mobile data if the page won't load.

On the dashboard you get the status, frequency, temperature, a chart of the last 40
readings, and a list of the samples you dipped. "Set Air Baseline" re-zeroes the ESP32 (the
probe must be dry). "Demo Simulation Mode" fakes readings, so you can look at the dashboard
without the hardware.

The LCD shows the status on the top line, and the drop (D:) and temperature (T:) on the
bottom line.

## Calibrating

The limits are at the top of the sketch (`AIR_LIMIT_HZ`, `PETROL_LIMIT_HZ`, `E20_LIMIT_HZ`).
Dip the probe in each liquid, write down the D: value, and set each limit about halfway
between two liquids. Dry the probe between samples.

## Safety

We didn't bring petrol into the hall, since it's an air-conditioned closed room. For the
demo we used liquids with similar dielectric constants:

- baby oil / liquid paraffin (about 2.1) in place of petrol
- cooking oil (about 3) for a higher reading
- water (about 80) for water contamination

Real fuel testing needs a ventilated lab and supervision, so we've left it for later.

## What works right now

- The probe circuit is on a breadboard and clearly tells air and water apart.
- The firmware, LCD and Wi-Fi dashboard all work.
- Temperature works when the DS18B20 is connected (it shows -- if it isn't).
- We haven't calibrated on real fuel yet.

## What's next

- Test with real fuel samples in a proper lab
- Detect E30 and kerosene mixing (the 3D sim already shows these)
- Insulated plates with a fixed gap, so readings stay steady
- A 3D-printed handheld case, battery power and a PCB

## AI use

We used Claude for the web dashboard design. The idea, circuit, hardware build, wiring and
testing were done by our team.

## Team

Team OffGrid
