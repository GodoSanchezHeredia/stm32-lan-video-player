# Reproductor de audio y video por Ethernet para STM32

[English](README.md)

Envía video y audio desde Windows o Linux a una **STM32F746G-DISCO**. La placa muestra el video en su LCD de 480 × 272 y reproduce audio estéreo por el conector de auriculares. El equipo que envía convierte los archivos con FFmpeg y transmite por TCP. La placa recibe cuadros a 30 fps, en color RGB332 o en monocromo.

## Requisitos

- **Placa** STM32F746G-DISCO, cable Ethernet y cable USB para el ST-LINK integrado. Usa el jack verde para los auriculares.
- **Firmware** STM32CubeIDE con el compilador GNU para STM32.
- **Equipo emisor** Python 3.8 o posterior para los scripts y Tkinter para abrir la interfaz gráfica desde el código fuente. FFmpeg y FFprobe se usan durante la conversión. El ejecutable de Ubuntu incluye Python y Tkinter.
- **Red local** Conexión Ethernet directa o mediante un switch en la misma subred.

En Windows, instala Python 3 con Tcl/Tk y agrega `ffmpeg.exe` y `ffprobe.exe` al `PATH`, o coloca ambos en `utils/`. En Debian o Ubuntu, instala las dependencias con:

```sh
sudo apt install python3 python3-tk ffmpeg
```

## Cargar el firmware y conectar la placa

1. Abre STM32CubeIDE e importa la raíz del repositorio mediante **File → Import → General → Existing Projects into Workspace**. Selecciona `stm32-lan-video-player`.
2. Selecciona la configuración **Debug**, elige **Project → Clean**, compila y graba con **Run** o **Debug** mediante ST-LINK. El binario ELF queda en `Debug/stm32-lan-video-player.elf`. **Release** también usa el script de enlace de Flash. En Debug, reanuda la ejecución si el depurador se detiene en `main`.
3. Conecta el RJ45 y configura el adaptador Ethernet del equipo emisor con los valores de la tabla. Deja vacíos los campos de puerta de enlace y DNS en esa interfaz.

| Equipo | IPv4 | Máscara |
| --- | --- | --- |
| PC | `192.168.4.10` | `255.255.255.0` (/24) |
| STM32 | `192.168.4.20` | `255.255.255.0` (/24) |

Los valores de la tabla corresponden a la configuración de fábrica para una conexión directa. La placa arranca con la IP fija `192.168.4.20` hasta que guardes otra configuración por USB.

`stm32-lan-video-player.ioc` describe la configuración inicial de la placa. Compila las fuentes incluidas en el repositorio. Si regeneras con CubeMX, revisa y conserva la integración de LwIP, SAI2 y DMA, la configuración MPU, los scripts de enlace y las llamadas al reproductor.

## Configurar la IP por USB

1. Conecta al PC el **USB del ST-LINK**. El configurador usa su puerto serie virtual. [Manual oficial de la placa](https://www.st.com/resource/en/user_manual/um1907-discovery-kit-for-stm32f7-series-with-stm32f746ng-mcu-stmicroelectronics.pdf)
2. Abre el configurador, selecciona el puerto serie y pulsa **Consultar** para ver el modo y la IP activos.
3. Elige **DHCP** o **IP fija**. Para IP fija, escribe la IPv4 y la máscara. Deja vacía la puerta de enlace para una conexión directa, o indica la de tu red.
4. Detén cualquier envío y deja que termine la reproducción en curso. Pulsa **Guardar y aplicar**. La placa guarda el cambio en Flash y se reinicia. Pulsa **Consultar** para ver la IP que debes usar en el emisor.

En modo DHCP, conecta la placa a una red con servidor DHCP. Si pasan 10 segundos con enlace Ethernet y sin una IP asignada, la placa usa `192.168.4.20/24` como respaldo hasta que vuelva a conectarse el cable. Si el configurador muestra **esperando una IP por DHCP**, vuelve a consultar después de unos segundos. La configuración sobrevive al apagado. Un borrado completo de la Flash restaura los valores de fábrica.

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

El puerto suele aparecer como `COM` seguido de un número en Windows o como `/dev/ttyACM0` en Ubuntu. Si Ubuntu rechaza el acceso al puerto y pertenece al grupo `dialout`, añade tu usuario con `sudo usermod -aG dialout "$USER"` y vuelve a iniciar sesión.

También puedes usar una terminal serie a **115200 baudios, 8N1**, sin control de flujo. Envía un comando por línea y espera su respuesta antes de enviar otro.

| Comando | Acción |
| --- | --- |
| `show` | Consulta el modo, el enlace y la IP activa |
| `dhcp` | Guarda DHCP y reinicia la placa |
| `static 192.168.1.50 255.255.255.0 192.168.1.1` | Guarda IP, máscara y puerta de enlace. La puerta de enlace se puede omitir |

## Convertir un video y enviarlo

Ejecuta estos comandos desde la raíz del proyecto. Reemplaza `entrada.mp4` por tu archivo. El convertidor conserva la relación de aspecto, centra la imagen sobre fondo negro y genera audio PCM estéreo de 16 bits a 44,1 kHz. Si falta la pista de audio, genera silencio. Guarda cada par de archivos en una carpeta con el nombre del video. Si ya existe esa carpeta, indica otra ubicación con `--salida`.

### Windows (PowerShell)

```powershell
.\utils\windows\convertir_video.bat ".\entrada.mp4"
.\utils\windows\enviar_video.bat --video ".\videos\entrada\entrada.rgb8"
```

Para abrir la interfaz gráfica, haz doble clic en `utils\windows\enviar_video.bat` o ejecuta el archivo sin argumentos.

### Ubuntu 24.04 LTS (x86-64)

```sh
./utils/linux/convertir_video.sh "./entrada.mp4"
./utils/linux/enviar_video --video "./videos/entrada/entrada.rgb8"
```

`utils/linux/enviar_video` es el ejecutable para Ubuntu 24.04 x86-64. Ábrelo sin argumentos para usar la interfaz gráfica en una sesión de escritorio. Si descargaste el proyecto como ZIP y los archivos perdieron sus permisos de ejecución, restáuralos antes de seguir los ejemplos:

```sh
chmod +x utils/linux/configurar_red.sh utils/linux/convertir_video.sh utils/linux/enviar_video utils/linux/enviar_video.sh
```

En otras distribuciones o arquitecturas, puedes usar `./utils/linux/enviar_video.sh` con los mismos argumentos y Python 3 instalado.

### Opciones de conversión y envío

- Agrega `--modo mono` al comando de conversión para generar `entrada.bin`.
- Si el WAV comparte nombre y directorio con el video, el emisor lo selecciona automáticamente. Usa `--wav RUTA` para elegir otro.
- La extensión determina el puerto. Usa `--ip` si cambiaste la dirección de la placa. Si indicas un puerto con `--puerto`, usa el que el firmware haya configurado para el formato del video.
- En la interfaz gráfica, selecciona el video, comprueba el WAV y pulsa **Iniciar envío**. **Detener envío** cierra la conexión. La placa puede seguir reproduciendo los bloques que ya recibió.
- La barra de progreso cuenta los cuadros entregados al socket del emisor. Consulta `displayed_frames` en el depurador para comprobar cuántos mostró el STM32.

También puedes ejecutar los scripts Python directamente desde la raíz. Usa `python` en Windows o `python3` en Linux.

```sh
python3 utils/convertir_video.py --help
python3 utils/enviar_video.py --help
```

### Empaquetar el emisor como ejecutable

Estos pasos son para reconstruir el emisor. Ejecútalos en el sistema operativo de destino con Tkinter instalado.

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

En Windows se genera `dist/enviar_video.exe`. En Linux se genera `dist/enviar_video`. Para actualizar el binario incluido, compila en Ubuntu 24.04 x86-64 y copia el resultado a `utils/linux/enviar_video`. Ambos aceptan los mismos argumentos. Al abrirlos sin argumentos se inicia la interfaz gráfica. El convertidor sigue usando FFmpeg y FFprobe.

## Arquitectura

```mermaid
flowchart LR
    SOURCE["Video de entrada"] --> FFMPEG["Convertidor FFmpeg"]
    FFMPEG --> FILES[".rgb8 o .bin + .wav"]
    FILES --> SEND["Emisor TCP · GUI o consola"]
    SEND -->|"Ethernet · TCP 5000 o 5001"| TCP["STM32 · LAN8742 y LwIP"]
    TCP --> RING["Anillo de 48 bloques en SDRAM"]
    RING --> VIDEO["Framebuffer RGB565 · LTDC"]
    RING --> AUDIO["PCM · DMA circular · SAI2"]
    VIDEO --> LCD["LCD integrada"]
    AUDIO --> CODEC["WM8994 · auriculares"]
```

LwIP procesa los datos en el bucle principal. Cuando el anillo se llena, TCP frena al emisor. La placa empieza después de acumular 12 bloques en monocromo o 36 en color. Si se cierra la conexión antes de alcanzar ese umbral, reproduce los bloques completos disponibles. En color, si el búfer se vacía con la conexión abierta, la placa mantiene la imagen y vuelve a acumular bloques antes de reanudar. Al cerrar el flujo, descarta una posible fracción final y acepta otra sesión después de reproducir el audio en cola.

El DMA circular de SAI2 marca el avance con cada grupo de 1 470 muestras por canal. El reproductor convierte la imagen a RGB565 y LTDC la publica en el siguiente intervalo vertical. Los framebuffers residen en SDRAM cacheable y el firmware limpia la caché antes de entregarlos a LTDC. Los descriptores y búferes de Ethernet y audio usan la sección `.media_player_dma` en SRAM no cacheable.

## Protocolo TCP

| Modo | Archivo | Puerto | Video por cuadro | Audio por cuadro | Total por bloque | Caudal útil a 30 fps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Monocromo | `.bin` | 5000 | 16 320 bytes | 5 880 bytes | 22 200 bytes | 5,33 Mbit/s |
| Color RGB332 | `.rgb8` | 5001 | 130 560 bytes | 5 880 bytes | 136 440 bytes | 32,75 Mbit/s |

Cada sesión TCP usa un modo fijo, determinado por el puerto. Cada bloque lleva una imagen de 480 × 272 y a continuación 1 470 pares de muestras estéreo PCM de 16 bits con el byte menos significativo primero. Dentro de cada par se envía primero el canal izquierdo. El emisor elimina la cabecera WAV y omite el audio que excede la duración del video. La longitud de cada bloque determina sus límites en el flujo TCP.

```mermaid
flowchart LR
    V0["Cuadro 0 · video raw"] --> A0["Cuadro 0 · PCM estéreo"]
    A0 --> V1["Cuadro 1 · video raw"]
    V1 --> A1["Cuadro 1 · PCM estéreo"]
    A1 --> REST["Bloques siguientes"]
```

Los píxeles van de izquierda a derecha y de arriba abajo, con filas consecutivas. Monocromo usa el bit más significativo primero, con `0` blanco y `1` negro (formato `monow` de FFmpeg). RGB332 usa un byte por píxel con tres bits de rojo, tres de verde y dos de azul, en ese orden desde el bit más significativo.

## Verificar en la placa

1. Comprueba desde el PC que `ping 192.168.4.20` responde. En el depurador, `media_player_stats.link_up` debe valer `1` con el cable conectado.
2. En Windows, comprueba el puerto con `Test-NetConnection 192.168.4.20 -Port 5001`. En Linux, usa `nc -vz 192.168.4.20 5001` si tienes Netcat. Usa el puerto 5000 para monocromo.
3. Envía un clip corto. Comprueba que aumentan `received_blocks`, `played_blocks` y `displayed_frames`. Escucha ambos canales y comprueba la sincronía con la LCD.
4. Si se producen cortes, observa `audio_underruns`, `audio_rebuffers`, `video_misses` y `audio_dma_errors`. Si el envío se interrumpe a mitad de un bloque, `dropped_partial_bytes` registra los bytes sobrantes descartados.

## Estructura y licencias

| Ruta | Contenido |
| --- | --- |
| `Core/Src/media_player.c` y `Core/Src/media_player_net.c` | Reproducción, interfaz Ethernet y recepción TCP |
| `Core/Inc/media_player*.h` | API del reproductor y parámetros del flujo |
| `Drivers/`, `Middlewares/`, `FATFS/` y `USB_HOST/` | Controladores, bibliotecas e integración de STM32Cube |
| `utils/` | Conversor, emisor, configurador de red por USB y lanzadores |
| `videos/` | Archivos convertidos localmente, ignorados por Git |

El código original del proyecto se distribuye bajo la [licencia MIT](LICENSE). Las dependencias conservan los avisos de sus autores. Consulta [STM32 HAL](Drivers/STM32F7xx_HAL_Driver/LICENSE.txt), [CMSIS](Drivers/CMSIS/LICENSE.txt), [STM32F7 CMSIS Device](Drivers/CMSIS/Device/ST/STM32F7xx/LICENSE.txt), [LAN8742](Drivers/BSP/Components/lan8742/LICENSE.txt), [WM8994](Drivers/BSP/Components/wm8994/wm8994.c), [USB Host](Middlewares/ST/STM32_USB_Host_Library/LICENSE.txt), [LwIP](Middlewares/Third_Party/LwIP/COPYING), [FreeRTOS](Middlewares/Third_Party/FreeRTOS/Source/tasks.c) y [FatFs](Middlewares/Third_Party/FatFs/src/ff.c).

Los archivos multimedia locales quedan fuera del repositorio. Usa videos propios o autorizados para las demostraciones.

El ejecutable de Ubuntu incluye componentes de terceros. Sus versiones y licencias figuran en [los avisos del ejecutable](utils/linux/AVISOS.txt).
