# Ethernet audio and video player for STM32

[Español](README.es.md)

Stream audio and video from Windows or Linux to an **STM32F746G-DISCO**. The board displays video on its 480 × 272 LCD and plays stereo audio through its headphone jack. The host converts media with FFmpeg and streams it over TCP. The board plays 30 frames per second in RGB332 color or monochrome.

## Requirements

- **Board** STM32F746G-DISCO, an Ethernet cable, and a USB cable for the built-in ST-LINK. Use the green jack for headphones.
- **Firmware** STM32CubeIDE with the GNU toolchain for STM32.
- **Host** Python 3.8 or later for the scripts and Tkinter to launch the GUI from source. Conversion uses FFmpeg and FFprobe. The Ubuntu executable includes Python and Tkinter.
- **Local network** A direct Ethernet connection or a switch on the same subnet.

On Windows, install Python 3 with Tcl/Tk and add `ffmpeg.exe` and `ffprobe.exe` to `PATH` or place both in `utils/`. On Debian or Ubuntu, install the dependencies with the following command.

```sh
sudo apt install python3 python3-tk ffmpeg
```

## Flash the firmware and connect the board

1. In STM32CubeIDE, use **File → Import → General → Existing Projects into Workspace** to import the repository root. Select `stm32-lan-video-player`.
2. Select the **Debug** configuration, choose **Project → Clean**, build, and flash over ST-LINK using **Run** or **Debug**. The ELF file is `Debug/stm32-lan-video-player.elf`. The **Release** configuration also uses the Flash linker script. If the debugger stops at `main`, resume execution.
3. Connect the RJ45 cable and configure the host's Ethernet adapter using the table below. Leave the gateway and DNS fields empty for that interface.

| Device | IPv4 | Subnet mask |
| --- | --- | --- |
| PC | `192.168.4.10` | `255.255.255.0` (/24) |
| STM32 | `192.168.4.20` | `255.255.255.0` (/24) |

The table lists the factory settings for a direct connection. The board starts with the static address `192.168.4.20` until you save a different configuration over USB.

`stm32-lan-video-player.ioc` describes the initial board configuration. Build the sources included in the repository. If you regenerate the project with CubeMX, check that it retains the LwIP, SAI2, and DMA integration, the MPU configuration, the linker scripts, and the player calls.

## Configure the IP address over USB

1. Connect the board's **ST-LINK USB port** to the PC. The configuration tool uses its virtual serial port. [Official board manual](https://www.st.com/resource/en/user_manual/um1907-discovery-kit-for-stm32f7-series-with-stm32f746ng-mcu-stmicroelectronics.pdf)
2. Open the configuration tool, select the serial port, and click **Consultar** (Read) to see the active mode and IP address.
3. Choose **DHCP** or **IP fija** (Static IP). For a static address, enter the IPv4 address and subnet mask. Leave the gateway blank for a direct connection or enter your network's gateway.
4. Stop any transfer and wait for playback to finish. Click **Guardar y aplicar** (Save and apply). The board saves the change to Flash and restarts. Click **Consultar** to find the IP address to use in the sender.

In DHCP mode, connect the board to a network with a DHCP server. If the Ethernet link is up and the board receives no address within 10 seconds, it uses `192.168.4.20/24` until the cable is reconnected. If the tool displays **esperando una IP por DHCP** (Waiting for a DHCP address), check again after a few seconds. The settings survive power loss. A full Flash erase restores the factory settings.

**Windows (PowerShell)**

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install pyserial
.\utils\windows\configurar_red.bat
```

**Ubuntu**

```sh
sudo apt install python3-serial python3-tk
./utils/linux/configurar_red.sh
```

The port typically appears as `COM` followed by a number on Windows or `/dev/ttyACM0` on Ubuntu. If Ubuntu denies access and the port belongs to the `dialout` group, add your user with `sudo usermod -aG dialout "$USER"` and sign in again.

You can also use a serial terminal at **115200 baud, 8N1**, with flow control disabled. Send one command per line and wait for its reply before sending another.

| Command | Action |
| --- | --- |
| `show` | Read the mode, link status, and active IP address |
| `dhcp` | Save DHCP mode and restart the board |
| `static 192.168.1.50 255.255.255.0 192.168.1.1` | Save the address, subnet mask, and optional gateway |

## Convert and send a video

Run these commands from the repository root. Replace `entrada.mp4` with your media file. The converter preserves the aspect ratio, centers the image on a black background, and produces 16-bit stereo PCM at 44.1 kHz. If the source has no audio track, it generates silence. Each output pair goes into a folder named after the video. If that folder already exists, set a different output location with `--salida`.

### Windows (PowerShell)

```powershell
.\utils\windows\convertir_video.bat ".\entrada.mp4"
.\utils\windows\enviar_video.bat --video ".\videos\entrada\entrada.rgb8"
```

To open the GUI, double-click `utils\windows\enviar_video.bat` or run it without arguments.

### Ubuntu 24.04 LTS (x86-64)

```sh
./utils/linux/convertir_video.sh "./entrada.mp4"
./utils/linux/enviar_video --video "./videos/entrada/entrada.rgb8"
```

`utils/linux/enviar_video` is the executable for Ubuntu 24.04 x86-64. Run it without arguments to open the GUI in a desktop session. If you downloaded the project as a ZIP and the files lost their execute permissions, restore them before running the examples.

```sh
chmod +x utils/linux/configurar_red.sh utils/linux/convertir_video.sh utils/linux/enviar_video utils/linux/enviar_video.sh
```

On other distributions or architectures, use `./utils/linux/enviar_video.sh` with the same arguments and Python 3 installed.

### Conversion and sending options

- Add `--modo mono` to the conversion command to generate `entrada.bin`.
- If the WAV shares the video's base name and directory, the sender selects it automatically. Use `--wav PATH` to select a different file.
- The file extension determines the port. Use `--ip` if you changed the board's address. If you set `--puerto`, use the port assigned to the video format in the firmware.
- In the GUI, select the video, check the WAV path, and click **Iniciar envío** (Start transfer). **Detener envío** (Stop transfer) closes the connection. The board may continue playing blocks it has already received.
- The progress bar counts frames handed to the sender's socket. Check `displayed_frames` in the debugger to see how many frames the STM32 displayed.

You can also run the Python scripts directly from the repository root. Use `python` on Windows or `python3` on Linux.

```sh
python3 utils/convertir_video.py --help
python3 utils/enviar_video.py --help
```

### Package the sender as an executable

Use these steps to rebuild the sender. Run them on the target operating system with Tkinter installed.

**Windows (PowerShell)**

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install PyInstaller==6.22.3
.\.venv\Scripts\python.exe -m PyInstaller --onefile --name enviar_video utils/enviar_video.py
```

**Ubuntu**

```sh
sudo apt install python3-venv
python3 -m venv .venv
.venv/bin/python -m pip install PyInstaller==6.22.3
.venv/bin/python -m PyInstaller --onefile --name enviar_video utils/enviar_video.py
```

The Windows build produces `dist/enviar_video.exe`. The Linux build produces `dist/enviar_video`. To update the bundled executable, build on Ubuntu 24.04 x86-64 and copy the result to `utils/linux/enviar_video`. Both executables accept the same arguments. Run either one without arguments to launch the GUI. The converter still uses FFmpeg and FFprobe.

## Architecture

```mermaid
flowchart LR
    SOURCE["Input video"] --> FFMPEG["FFmpeg converter"]
    FFMPEG --> FILES[".rgb8 or .bin + .wav"]
    FILES --> SEND["TCP sender · GUI or CLI"]
    SEND -->|"Ethernet · TCP 5000 or 5001"| TCP["STM32 · LAN8742 and LwIP"]
    TCP --> RING["48-block ring buffer in SDRAM"]
    RING --> VIDEO["RGB565 framebuffer · LTDC"]
    RING --> AUDIO["PCM · circular DMA · SAI2"]
    VIDEO --> LCD["Built-in LCD"]
    AUDIO --> CODEC["WM8994 · headphones"]
```

LwIP processes data in the main loop. TCP slows the sender when the ring buffer fills. Playback starts after the board buffers 12 blocks in monochrome or 36 blocks in color. If the connection closes before the threshold is reached, the board plays the complete blocks it has received. In color mode, if the buffer empties while the connection is open, the board holds the last image and refills the buffer before resuming. At the end of the stream, the receiver discards any partial final block and accepts a new session after it plays the queued audio.

SAI2's circular DMA advances playback with each group of 1,470 samples per channel. The player converts the image to RGB565 and LTDC presents it during the next vertical blanking interval. The framebuffers live in cacheable SDRAM, and the firmware cleans the cache before LTDC reads them. The Ethernet descriptors and buffers and the PCM audio buffers use the `.media_player_dma` section in non-cacheable SRAM.

## TCP protocol

| Mode | File | Port | Video per frame | Audio per frame | Total per block | Payload rate at 30 fps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Monochrome | `.bin` | 5000 | 16,320 bytes | 5,880 bytes | 22,200 bytes | 5.33 Mbit/s |
| RGB332 color | `.rgb8` | 5001 | 130,560 bytes | 5,880 bytes | 136,440 bytes | 32.75 Mbit/s |

Each TCP session uses a fixed mode determined by the port. A block contains one 480 × 272 frame followed by 1,470 pairs of little-endian 16-bit stereo PCM samples. The left channel comes first in each pair. The sender strips the WAV header and skips any audio beyond the video's duration. The fixed block size determines block boundaries in the TCP stream.

```mermaid
flowchart LR
    V0["Frame 0 · raw video"] --> A0["Frame 0 · stereo PCM"]
    A0 --> V1["Frame 1 · raw video"]
    V1 --> A1["Frame 1 · stereo PCM"]
    A1 --> REST["Subsequent blocks"]
```

Pixels are ordered left to right and top to bottom in consecutive rows. Monochrome stores the most significant bit first and uses `0` for white and `1` for black (FFmpeg's `monow` format). RGB332 stores one byte per pixel, with three red bits, three green bits, and two blue bits in that order from the most significant bit.

## Verify playback on the board

1. From the PC, check that `ping 192.168.4.20` receives a reply. With the cable connected, `media_player_stats.link_up` should read `1` in the debugger.
2. On Windows, check the port with `Test-NetConnection 192.168.4.20 -Port 5001`. On Linux, use `nc -vz 192.168.4.20 5001` if Netcat is installed. Use port 5000 for monochrome.
3. Send a short clip. Check that `received_blocks`, `played_blocks`, and `displayed_frames` increase. Listen to both audio channels and check that the audio and LCD stay in sync.
4. If playback breaks up, check `audio_underruns`, `audio_rebuffers`, `video_misses`, and `audio_dma_errors`. If a transfer stops partway through a block, `dropped_partial_bytes` records how many trailing bytes were discarded.

## Project layout and licenses

| Path | Contents |
| --- | --- |
| `Core/Src/media_player.c` and `Core/Src/media_player_net.c` | Playback, Ethernet interface, and TCP reception |
| `Core/Inc/media_player*.h` | Player API and stream parameters |
| `Drivers/`, `Middlewares/`, `FATFS/`, and `USB_HOST/` | STM32Cube drivers, libraries, and integration |
| `utils/` | Converter, sender, USB network configuration tool, and launchers |
| `videos/` | Locally converted files ignored by Git |

The project's original code is distributed under the [MIT license](LICENSE). Dependencies retain their authors' notices. [STM32 HAL](Drivers/STM32F7xx_HAL_Driver/LICENSE.txt), [CMSIS](Drivers/CMSIS/LICENSE.txt), [STM32F7 CMSIS Device](Drivers/CMSIS/Device/ST/STM32F7xx/LICENSE.txt), [LAN8742](Drivers/BSP/Components/lan8742/LICENSE.txt), [WM8994](Drivers/BSP/Components/wm8994/wm8994.c), [USB Host](Middlewares/ST/STM32_USB_Host_Library/LICENSE.txt), [LwIP](Middlewares/Third_Party/LwIP/COPYING), [FreeRTOS](Middlewares/Third_Party/FreeRTOS/Source/tasks.c), and [FatFs](Middlewares/Third_Party/FatFs/src/ff.c).

Local media files stay out of the repository. Use media you own or have permission to use for demonstrations.

The Ubuntu executable bundles third-party components. The package notices list their versions and licenses. [Ubuntu executable notices](utils/linux/AVISOS.txt)
