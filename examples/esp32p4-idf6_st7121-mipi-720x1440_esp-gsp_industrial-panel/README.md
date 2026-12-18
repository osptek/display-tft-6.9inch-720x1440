# ESP-GSP Industrial Panel

This project runs the ESP-GSP
[industrial_panel](https://github.com/espressif/esp-gsp/tree/master/examples/scenarios/industrial_panel)
scene, adapted from its 1024x600 layout to this board's 1440x720 logical
landscape resolution:

1. initialize the ESP-LCD target with `hw_init`;
2. create the generated bundle configuration with `gsp_bundle_config()`;
3. start GSP and the industrial controller with
   `esp_gsp_esp_lcd_start_prepared()`;
4. drive the simulated process telemetry, page navigation, alert drawer and
   pressure setpoint drawer through the generated typed API.

The UI contains Overview, Live process, Maintenance and Trend inspector pages,
plus pull-down Process alerts and Pressure setpoint drawers. See the
[example index](https://github.com/espressif/esp-gsp/blob/master/examples/README.md) for controls, media, product scenarios and
performance measurements.

## Run the existing C UI logic on a PC

The browser preview runs the same C controller as the device. It requires
Python 3.10+, CMake 3.20+ and a native C11 compiler. From the project
directory in an ESP-IDF terminal, selecting the target installs the project
dependencies without connecting a board.

```sh
python -m pip install -U esp-gsp-tools
idf.py set-target esp32p4
python managed_components/espressif__esp-gsp/tools/sim_bridge/run.py --project pc
```


The panel simulation ticks every 50 ms and updates its telemetry every 1000 ms.
Its logic is in `main/industrial_ui.c`. After the dependency is installed, only
the last command is needed to run it again.
The runner selects the tools for the installed component. See
[sim_bridge](https://github.com/espressif/esp-gsp/blob/master/tools/sim_bridge/README.md) for Windows paths, build-only
usage, protocol version requirements and C API limitations.

## Preview without hardware

`esp-gsp-tools` downloads, verifies and caches the matching tools. From the
example directory, use the GSPC version in the installed component's
`.gspc_version` and the ESP-GSP version in its `idf_component.yml`.
The scene assets (`scenes/artwork/`) and fonts (`fonts/Ubuntu-*.ttf`) are
already present in this project.

```sh
python -m pip install -U esp-gsp-tools
python -m gsp.execute --version "<GSPC version>" gspc pack scenes/industrial.json --deployable -o industrial.gspb
python -m gsp.execute --version "<ESP-GSP version>" sim --bundle industrial.gspb
```

To download the tools manually on **Windows x64**, use the matching GSPC
and simulator ZIP files in the [compatibility reference](https://docs.espressif.com/projects/esp-gsp/master/reference/compatibility/index.html).
From the example directory, extract the archives into `tools/gspc` and
`tools/sim` respectively. In PowerShell, run:

```powershell
.\tools\gspc\gspc.exe pack scenes/industrial.json --deployable -o industrial.gspb
.\tools\sim\sim.exe --bundle industrial.gspb
```

For CI or a remote terminal, add
`--headless --frames 3 --dump industrial.ppm`.

## Build for hardware

This project supports only **ESP32-P4** with the 6.9" 720x1440 ST7121P
MIPI-DSI incell panel and ST7123 touch. Export the ESP-IDF 6.x environment,
then build:

```sh
idf.py -B build \
  -D SDKCONFIG=build/sdkconfig \
  -D SDKCONFIG_DEFAULTS=sdkconfig.defaults \
  set-target esp32p4 build
```

Native RGB888 uses the same industrial scene:

```sh
idf.py -B build_esp32p4_rgb888 \
  -D SDKCONFIG=build_esp32p4_rgb888/sdkconfig \
  -D SDKCONFIG_DEFAULTS=sdkconfig.defaults \
  -D GSP_RGB888=ON \
  set-target esp32p4 build
```

## Landscape orientation

The panel scans natively at 720x1440 portrait. This project builds in
landscape: `CONFIG_EXAMPLE_DISPLAY_ROTATION_90` (in `sdkconfig.defaults`)
rotates the logical 1440x720 scene into the panel, and `main/CMakeLists.txt`
requires rotation 90/270 for `scenes/industrial.json`. `hw_touch.c` passes
the ST7123 native panel coordinates through unchanged; ESP-GSP's esp_lcd
integration maps them into the logical orientation with the same display
rotation, so touch follows the screen automatically. To flip the landscape
orientation, choose rotation 270 under `Example HW Init -> Display rotation`;
screen and touch both follow.

`scenes/industrial.json` and the trend plot geometry constants in
`main/industrial_ui.c` are scaled from the upstream 1024x600 scene to
1440x720 (x * 1440/1024, y * 720/600, font sizes * 1.2). The overview
illustration is placed at its native 540x360 size and the pneumatic SVG is
scaled uniformly to preserve aspect ratio.

ESP-IDF automatically loads the matching `sdkconfig.defaults.<target>` after
the base file. See the [Kconfig guide](https://docs.espressif.com/projects/esp-gsp/master/reference/kconfig/index.html) before changing
framework capacities, features, or task memory placement.
