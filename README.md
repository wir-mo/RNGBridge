# RNGBridge

Firmware for RNGBridge and RS485Bridge, small ESP8266 boards that connect solar charge controllers, smart batteries and
inverters to your WiFi using RS232 or RS485.

Looking for build instructions, setup guides or a list of tested devices? Have a look at the
[documentation](https://github.com/enwi/RNGBridgeDoc). This repository contains the source code.

## Features
- Web interface with live data and configuration
- [MQTT](https://github.com/enwi/RNGBridgeDoc/blob/main/mqtt.md) including Home Assistant discovery
- Upload to [PVOutput](https://github.com/enwi/RNGBridgeDoc/blob/main/pvoutput.md) (charge controllers only)
- [Automatic control](https://github.com/enwi/RNGBridgeDoc/blob/main/control.md) of the load output and three additional
  outputs
- [REST API](#rest-api)
- Software updates from the web interface

## Supported devices
The device type is selected in the web interface under `Settings > Device`.

| Device type                        | Notes                                                              |
|:-----------------------------------|:-------------------------------------------------------------------|
| Renogy controller                  | Rover, Wanderer and Adventurer                                     |
| Renogy battery                     | Smart lithium batteries                                            |
| Epever controller                  | Tracer and XTRA                                                    |
| Renogy inverter (**experimental**) | Read only, see [below](#renogy-inverters)                          |
| Auto detect                        | Default, identifies the devices above and then selects the matching type |
| Dummy                              | Generates test data, no device needed                              |

### Auto detection
A new device looks for a connected device until it finds one, saves its type and address and restarts. Use
`Settings > Device > Detect device` to do this again, for example after connecting a different device. Select the type
manually if there are multiple devices on the same RS485 bus or if nothing is found. `http://<ip>/api/diagnostics` shows
what was received while searching.

See the [compatibility list](https://github.com/enwi/RNGBridgeDoc/blob/main/controllers.md) for tested models and the
hardware version they need.

### Renogy inverters
Support is based on [community findings](https://github.com/cyrils/renogy-bt) for the `RIV4835CSH1S` and `RIV1230RCH` and
has not been tested with this firmware yet. Other models like the `RIV2430HCS` might use different registers, so compare
all values with the display of the inverter before using them to control outputs. `RIV...PCH` models are known to use a
different layout and are not decoded.

- Set the address to `32`
- Check the pinout in the manual of the inverter before connecting anything. The RJ45 port can have 5V and CAN on other
  pins than a charge controller

If you own an inverter, you can help by opening an [issue](https://github.com/enwi/RNGBridgeDoc/issues) with the model,
the output of `http://<ip>/api/diagnostics` and the values shown on the display at the same time.

## Getting started
1. Flash the firmware, either with the [build instructions](#building) below or a
   [release](https://github.com/enwi/RNGBridgeDoc/releases)
2. Connect to the access point of the device, its name starts with `rngbridge`, and open http://192.168.4.1
3. Enter your WiFi under `Settings > WiFi` and select your device under `Settings > Device`

## Updating
Open `Settings > Software update`, select a version and press install. Your browser downloads the software from
[RNGBridgeDoc](https://github.com/enwi/RNGBridgeDoc), sends it to the device and checks that the new version is running
after the restart. If the upload fails, the device keeps its current version and the reason is shown.

- Your browser needs internet access, the device does not
- Keep the page open until the update is done
- Only versions newer than 2.12.0 can be installed this way, older ones need to be uploaded manually

You can always select a downloaded binary under `Manual update` instead.

## REST API
| Method | Path               | Description                                                                        |
|:-------|:-------------------|:-----------------------------------------------------------------------------------|
| `GET`  | `/api/state`       | Current data, see the [documentation](https://github.com/enwi/RNGBridgeDoc/blob/main/rest.md) |
| `POST` | `/api/control`     | Control outputs, for example `{"load": true, "out1": false}`                       |
| `GET`  | `/api/config`      | Read the configuration                                                             |
| `POST` | `/api/config`      | Change the configuration, restarts the device                                      |
| `GET`  | `/api/diagnostics` | Raw registers of the connected device (inverters and auto detection)                |
| `POST` | `/ota`             | Upload a software binary as `multipart/form-data`, restarts the device             |
| `GET`  | `/events`          | Live data as server-sent events                                                    |

There is no authentication, so do not make the device reachable from the internet.

## Hardware
| Pin       | Function                                  |
|:----------|:------------------------------------------|
| `D0`      | LED                                       |
| `D1`/`D2` | SCL/SDA (QWIIC)                           |
| `D4`      | Debug output, 115200 baud                 |
| `D5`      | Out1                                      |
| `D6`      | Out2                                      |
| `D7`      | Out3                                      |
| `D8`      | RS485 direction                           |
| `RX`/`TX` | RS232 or RS485 to the device, 9600 baud for Renogy |

## Building
You need [PlatformIO](https://platformio.org/). The web interface is a submodule, so clone recursively:

```shell
git clone --recursive https://github.com/wir-mo/RNGBridge.git
cd RNGBridge
pio run                          # build
pio run -t upload                # build and flash using USB
pio run -e d1_mini_debug -t upload -t monitor
```

The web interface is already included as `src/RNGBridgeUI/cpp/index.html.gz.h`. See
[RNGBridgeUI](https://github.com/wir-mo/RNGBridgeUI) for how to change it.

### Adding a device
1. Create a class in `src/device` which implements `RSDevice`, `Renogy.h` is a good starting point
2. Add it to `DeviceType` and its string conversions in `src/Config.h`
3. Create it in `changeDeviceType` in `src/main.cpp`
4. Add a request which identifies it to `src/device/AutoDetect.h`, if possible
5. Add it to `deviceOptions` in `src/RNGBridgeUI/src/App.vue`

### Releasing
1. Update the `src/RNGBridgeUI` submodule, if the web interface changed
2. Set `SOFTWARE_VERSION` in `src/Constants.h`, for example to `2.13.0`, commit and push
3. Push a tag with exactly the same version, without a leading `v`

   ```shell
   git tag 2.13.0
   git push origin 2.13.0
   ```
4. Wait for the [release workflow](https://github.com/wir-mo/RNGBridge/actions/workflows/release.yml). It builds
   everything, commits the binary to [RNGBridgeDoc](https://github.com/enwi/RNGBridgeDoc) and creates a draft release
5. Open the [draft](https://github.com/enwi/RNGBridgeDoc/releases), write the release notes and publish it. Do not change
   the tag or the target of the draft

Nothing is visible to users before the draft is published. From then on the web interface and the web installer offer the
new version, neither needs to be changed for it. Versions like `2.13.0-beta1` become a pre-release, which can be selected
in the web interface but is neither announced as an update nor used by the web installer.

If the workflow fails, nothing has to be cleaned up unless a draft already exists. Fix the problem, then move the tag:

```shell
git tag -f 2.13.0
git push -f origin 2.13.0
```

The workflow needs the secret `GH_PAT`, a token with read and write access to the contents of RNGBridgeDoc.

## License
[GPL-3.0](LICENSE)
