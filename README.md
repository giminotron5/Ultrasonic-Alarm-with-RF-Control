# Arduino Ultrasonic Alarm with 433 MHz RF Remote Control

A configurable ultrasonic motion alarm built with Arduino-compatible hardware. It combines an **SRF05 ultrasonic sensor**, a **433 MHz ASK/RF remote**, and a buzzer and siren output to detect changes in the monitored distance and control the alarm remotely.

The firmware is written for **Arduino Uno** and **STM32F103C8T6 Blue Pill** using **PlatformIO** and the Arduino framework.

## Features

- Ultrasonic distance monitoring with an SRF05 sensor
- Motion detection against a calibrated distance baseline
- Confirmation using a rolling sample window to reduce false alarms
- 433 MHz ASK remote input using the RCSwitch library
- Selectable two-button or three-button remote operation
- Optional remote learning with codes saved to EEPROM
- Configurable buzzer and siren output polarity
- Serial debug messages for setup and operation
- PlatformIO environments for Arduino Uno and STM32 Blue Pill

## Hardware

You will need:

- Arduino Uno **or** STM32F103C8T6 Blue Pill
- SRF05 ultrasonic distance sensor
- 433 MHz ASK/OOK RF receiver compatible with RCSwitch
- Compatible fixed-code RF remote
- Buzzer and siren, with suitable driver circuitry
- Momentary push button for remote learning (optional when learning is disabled)
- Jumper wires and a suitable power supply

> **Electrical safety:** Do not drive a siren or other high-current load directly from an MCU pin. Use a properly rated transistor, MOSFET, or relay driver and an appropriate power supply. Check the sensor Echo voltage against the selected board's input limits; use level shifting if required. This project uses fixed-code RF control and is not designed as a secure or safety-certified alarm system.

## Wiring

Connect the components to the pin mapping for the selected board:

| Signal | Arduino Uno | STM32F103C8T6 Blue Pill |
| --- | --- | --- |
| RF receiver data | D2 | PA0 |
| SRF05 Trigger | D7 | PB0 |
| SRF05 Echo | D6 | PB1 |
| Buzzer control | D9 | PB10 |
| Siren driver control | D10 | PB11 |
| Learn button (optional) | D8 | PB12 |

Connect the learning button between its pin and **GND**; the firmware enables the internal pull-up and treats a LOW input as pressed. Connect all grounds together. Follow the SRF05 and RF receiver module pin labels for their power and ground connections.

The output polarities are configurable in `src/main.cpp`. The defaults are an active-high buzzer and an active-low siren control signal.

## Build and upload

1. Install [PlatformIO](https://platformio.org/install) (for example, the PlatformIO IDE extension for VS Code).
2. Clone or download this repository and open its project folder in PlatformIO.
3. In `src/main.cpp`, set `BOARD_TYPE` to match your hardware:
   - `1` for Arduino Uno (the current default)
   - `2` for STM32F103C8T6 Blue Pill
4. Build and upload using the matching PlatformIO environment:

   **Arduino Uno**

   ```sh
   pio run -e Arduino_Uno
   pio run -e Arduino_Uno -t upload
   ```

   **STM32F103C8T6 Blue Pill**

   ```sh
   pio run -e STM32F103C8T6_BluePill
   pio run -e STM32F103C8T6_BluePill -t upload
   ```

PlatformIO installs the declared RCSwitch dependency automatically. Select the environment and upload method appropriate for your board and hardware setup.

## Remote control

Choose the remote layout with `REMOTE_CONTROL_MODE` in `src/main.cpp`:

| Mode | Button 1 | Button 2 | Button 3 |
| --- | --- | --- | --- |
| `2` | Arm, or silence an active alarm | Disarm | Not used |
| `3` (default) | Arm | Disarm | Silence an active alarm |

The system starts armed by default (`SYSTEM_DEFAULT_ACTIVE true`). Change this setting if you want it to start disarmed.

### Learn a remote

Remote learning is enabled by default (`ENABLE_LEARNING 1`).

1. Hold the learn button for **10 seconds**.
2. When the firmware signals learning mode, press the remote button for Button 1.
3. Wait for the confirmation tone, then press Button 2. In three-button mode, repeat for Button 3.
4. The learned codes are saved to EEPROM after all configured buttons have been received successfully.

Each button must be learned within 30 seconds. The firmware waits until RF transmissions stop before accepting a code. If learning times out, it aborts without replacing the previously saved remote. When EEPROM has no valid learned remote, the firmware uses the default codes defined in `src/main.cpp`; change those constants if needed.

Set `ENABLE_LEARNING` to `0` to disable learning and use only the configured default remote codes. The learn button pin is then not used.

## Motion detection and alarm behavior

- When armed, the firmware samples the ultrasonic sensor at a 50 ms interval.
- It takes five initial readings to establish a distance baseline.
- A reading that differs from the baseline by at least 8 cm is considered motion. A missing echo is also treated as a change once a valid baseline exists.
- The alarm activates when at least three of the latest five readings indicate motion.
- Pressing the silence button turns off the siren for 20 seconds. The system then returns to its idle monitoring state and calibrates the sensor baseline again.
- Disarming turns off the siren and resets the motion detector.

The default maximum detection distance is configured as 390 cm. Sensor placement, nearby surfaces, power stability, and the monitored environment can affect detection reliability; test the assembled system in its intended location.

## Configuration

The main firmware settings are grouped near the top of `src/main.cpp`:

| Setting | Purpose |
| --- | --- |
| `BOARD_TYPE` | Select Uno or Blue Pill pin definitions |
| `ENABLE_LEARNING` | Enable or disable remote learning |
| `ENABLE_SERIAL_DEBUG` | Enable or disable serial output (9600 baud) |
| `REMOTE_CONTROL_MODE` | Select the two- or three-button layout |
| `SYSTEM_DEFAULT_ACTIVE` | Select the state at startup |
| `DEFAULT_BUTTON1_VALUE`, `DEFAULT_BUTTON2_VALUE`, `DEFAULT_BUTTON3_VALUE` | Set fallback RF codes |
| `MAX_DETECTION_DISTANCE_CM` | Configure the intended maximum detection range |
| `MOTION_THRESHOLD_CM` | Set the baseline distance change needed to indicate motion |
| `MOTION_CONFIRMATION_WINDOW`, `MOTION_CONFIRMATION_COUNT` | Configure motion confirmation |
| `SIREN_MUTE_DURATION_MS` | Set the silence interval before monitoring resumes |
| `BUZZER_ACTIVE_HIGH`, `SIREN_ACTIVE_LOW` | Match output polarity to the connected hardware |

`platformio.ini` defines the available PlatformIO environments and the RCSwitch dependency.

## Troubleshooting

- **Remote commands are not recognized:** Check receiver power, ground, and data wiring; confirm the remote is compatible with RCSwitch fixed-code decoding; and learn the remote or update the default code constants.
- **Alarm triggers unexpectedly:** Check sensor alignment, power and wiring, and nearby reflective surfaces. Adjust the motion threshold or confirmation settings for the installation.
- **No distance baseline is established:** Verify the SRF05 Trigger and Echo pins, sensor power, and Echo voltage compatibility with the board.
- **Buzzer or siren output behaves backwards:** Adjust `BUZZER_ACTIVE_HIGH` or `SIREN_ACTIVE_LOW` to match the driver circuit.
- **Blue Pill upload fails:** Check that the selected PlatformIO environment matches the hardware and that the board's bootloader/programming interface is configured for your upload method.

## Libraries and framework

- [RCSwitch](https://github.com/sui77/rc-switch) for supported RF remote decoding
- Arduino framework
- PlatformIO build environments defined in `platformio.ini`
