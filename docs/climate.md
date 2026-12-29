# Temperature and humidity

The SHTC3 sensor feels inkpad's own warmth. `Warmth` in `components/core/climate.cpp` estimates it, and Home shows the rest.

## Measured on 2026-12-29

inkpad ran on battery beside another Muse device, which showed 23 °C at 1:40, about 1:50 and 1:56 PM (whole degrees, accuracy unknown).
inkpad had been in standby for up to 7 minutes, was woken at 1:38 PM, used for reading, then for notes, todos and Muse.

| Awake | The sensor felt | Above 23 °C |
|---|---|---|
| 0 s | 23.1 °C | 0.1 |
| 88 s | 23.9 °C | 0.9 |
| 5 min | 25.0 °C | 2.0 |
| 10 min | 26.2 °C | 3.2 |
| 17 min | 27.0 °C | 4.0 |

- The warmth grows towards 4.5 °C, 63% of it within 700 s. Taking it off gives 23.0 to 23.5 °C for all 19 readings, which are now a test.
- Cooling (63% in 240 s) is a rough estimate: all that is known is that about 2 °C was gone after at most 7 minutes of standby.
- Humidity is shown as read: 53 to 54% against 54% while awake, 54% against 59% just after standby. By physics warmer air should read drier, but
  correcting for that would have given about 68%, much further off.

## With 0.8.2's correction, 2026-12-29, 2:22 to 2:43 PM

On battery it showed 21.6 °C on waking, 22.7 °C after 4 minutes and 21.8 °C after 15. Then, on USB, it fell to
20.3 °C at 22 minutes, because the sensor cooled from 25.5 to 24.3 °C while the estimate kept rising. That was the room: the
heater was off, and the user reported 16 °C at about 2:45 PM, when inkpad showed 19.9 °C (sensor 24.0 °C). So it does not take off too much; it read
about 4 °C too high. Charging and a case that cools more slowly than the air can both do that, and a changing room can't tell them apart.
Compare again on battery, once the room has been steady for half an hour.

## Not covered

- Charging adds warmth: it felt 24.6 °C after 8 minutes in standby on USB, about 1.5 °C more than on battery. Not corrected.
- At 1:18 PM that day it felt 28.6 °C where the other device was said to show 21 °C. The formula explains at most 4.5 °C of that.
- After power-off or an install the estimate starts from cold, so a warm inkpad shows too much for a few minutes.

To measure again: use it on battery, then plug it in and keep it awake for two minutes. The readings (up to 300, kept through standby) appear in the
USB log with the tag `air`.
