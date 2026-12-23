# CAN-LINK: self-built telematics for the Škoda Superb III

[Deutsch](README.md) | **English**

![The finished box](bilder/box.jpg)

CAN-LINK is a self-built box with LTE and GPS. It sits on the car's comfort CAN bus, listens to it and presents the car as a device in Home Assistant. From there the car can also be controlled. No manufacturer app, subscription or cloud is needed.

Built and tested on one Superb III estate facelift (2019, 2.0 TSI 4x4, MQB platform, Columbus infotainment, factory parking heater, Kessy). Other MQB cars are built similarly but have not been tested.

This page is the English overview. The detailed documents, the names of the entities in Home Assistant and the comments in the source code are in German.

## How it fits together

```
Car (comfort CAN) ── transceiver ── ESP32 with LTE and GPS
                                         │  MQTT over WebSocket and TLS, port 443
                                         ▼
                       reverse proxy ── Mosquitto ── Home Assistant
```

- The box only converts, reports and executes commands. Automations live in Home Assistant, so they can be changed without new firmware.
- A table that reaches the box over MQTT defines which CAN message carries which value. A new value is a new line.
- Firmware updates come over LTE. If a new version does not prove itself, the box returns to the previous one on its own.

| Folder or file | Content |
|---|---|
| [hardware.md](hardware.md) | Parts, wiring, case, installation |
| [verhalten.md](verhalten.md) | What the entities and commands do exactly, and why |
| [firmware/canlink](firmware/canlink/README.md) | Firmware: structure, building, flashing, testing |
| [auswertung/funde.md](auswertung/funde.md) | Which CAN message means what, and the commands sent |
| `auswertung/` | Scripts and lists for analysing recordings, two short sample recordings |
| `gehaeuse/entwurf3/` | Case for 3D printing (STL), including the Python source |

## What the box reads

Doors, windows, sunroof, locks and alarm; ignition, engine, speed, gear, temperatures, battery voltage; fuel, odometer, consumption, service; lights, wipers, steering, seat belts, driver assistance; climate control, seat and steering wheel heating, parking heater; speed limit, warning lamps, acceleration, crash; plus the position and the state of the box itself. Each line of `firmware/canlink/tabelle/tabelle.csv` is one entity, except lines of type `i` (state of a built-in entity). Built-in entities are in the list `e[]` in `main/werte.c`.

Not found on the comfort CAN: parking brake, parking sensors, rear seat heating, interior lights, brake pressure, tyre pressure as a value, amount of rain.

## What the box controls

The box only transmits while "Box Sendefreigabe" (transmit enable) is on. The commands in the table are built in and tested on the car. For experiments there is also `befehl/bap`: single BAP frames, only to the control units and functions on the allowlist in `main/bap.c`. The box does not accept arbitrary messages.

| Function | Parked | Ignition on | Driving |
|---|---|---|---|
| Central locking, lock/unlock | yes | yes, engine off | blocked |
| Parking heater on/off, 10 to 60 min, heat/ventilate | yes | yes | available, not tested |
| Target temperature left and right (16 to 29.5 °C), air recirculation, A/C, AUTO, sync, fan 1 to 7, air distribution, windscreen heating, max defrost | - | yes | yes |
| Seat heating front, steering wheel heating (0 to 3) | - | yes | yes |
| Ambient light: colour, mode, brightness, colour per driving mode, flash | yes, flash only while the car is awake | yes | yes |
| Driver profile (changes seat, mirrors, climate, ambient light) | pointless, unlocking selects it again | yes, also with the engine running and in D | blocked while rolling |
| Flash the indicators, honk and flash, 1 to 10 times | yes | blocked | blocked |

**Not possible** (tested): moving windows, sunroof and blind, tailgate, single indicators, honking without flashing, setting the driving mode, rear window and mirror heating, switching the car's own alarm (signed channel), child lock.

## Safety

- This is a modification of a vehicle. If you rebuild it, you do so at your own risk.
- The box does not code or flash control units and writes nothing over diagnostics. Without the Y adapter and the hardwire kit the car is back to its original state.
- It listens only and acknowledges nothing while idle, so the car can go to sleep.
- The box itself blocks locks, indicators, horn and driver profile while driving, independently of Home Assistant.
- A new message is sent for the first time only while stationary, with someone at the car.
- The car's own eCall is left untouched. The crash report of the box is an addition, not a replacement.
- The box can unlock the car. Protect the MQTT server accordingly: whoever can publish there can open the doors.

## Building your own

1. Get the parts, wire them up, print the case: [hardware.md](hardware.md).
2. Prepare the server: an MQTT broker with WebSocket access (Mosquitto here) behind a reverse proxy with a valid certificate, only port 443 reachable from outside (port forwarding in the router). No anonymous access, a separate user just for the box with a long random password, with rights only on `canlink/superb/#` and `homeassistant/+/canlink_superb/#`.
3. Set up the MQTT integration in Home Assistant; the car announces itself (discovery).
4. Build the firmware, flash it over "TTL" and set server, password and APN: [firmware/canlink](firmware/canlink/README.md#aufspielen-über-ttl).
5. For the tool `canlink.py` on the server, create a second MQTT user with the same rights and the credentials file `~/.canlink.ini` (format in the header of the script). Then send the table: `canlink.py tabelle tabelle.csv`. Read only at first and compare the values at the car, then turn on transmitting.

> **Never power "USB" (supply) and "TTL" (laptop) at the same time.** The 5 V lines of both sockets are connected without a diode and can damage the box. Unplug the supply first.

## Licence

[MIT](LICENSE). `auswertung/vw_mqb.dbc` comes from [opendbc](https://github.com/commaai/opendbc) (MIT, [licence text](auswertung/vw_mqb.LICENSE)); the BAP message scheme is based on [BAP_RE](https://github.com/MIGINC/BAP_RE) (MIT).

This is a private project with no connection to Škoda or Volkswagen.
