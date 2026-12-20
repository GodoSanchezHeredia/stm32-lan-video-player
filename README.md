# Bad Apple!! en STM32F746G-DISCO

El proyecto de STM32CubeIDE escucha en **192.168.4.20**, con TCP **5000 para monocromo** y **5001 para color**. Conecta el RJ45 directamente a la laptop, configura su adaptador Ethernet en **192.168.4.10/24** sin puerta de enlace y usa el ST-LINK por USB para programar y depurar. La placa usa IP fija, máscara 255.255.255.0 y puerta de enlace 0.0.0.0, con DHCP desactivado.

LwIP, LAN8742 y WM8994 están incluidos en el proyecto. Importa la carpeta como proyecto existente de STM32CubeIDE y usa la configuración Flash de Debug o Release. La aplicación usa los pines y los controladores HAL del proyecto base. La integración de LwIP y los cambios a SAI2, MPU y linker se hicieron en el proyecto de CubeIDE y sus fuentes. Una regeneración desde el archivo .ioc requiere conservar esos cambios.

## Enviar desde Windows

Abre **abrir_badapple.bat** con doble clic. La GUI busca primero los archivos junto a los scripts y luego en la subcarpeta badapple. Permite seleccionar otras rutas y cambiar la IP o el puerto. La barra cuenta los cuadros entregados al socket de la laptop. Al detener el envío o cerrar la ventana, se cierra el socket.

Desde PowerShell, en la carpeta del proyecto, para los archivos que ya están en la subcarpeta badapple:

```powershell
py -3 .\enviar_badapple.py --bin ".\badapple\badapple.bin" --wav ".\badapple\badapple.wav" --ip 192.168.4.20 --puerto 5000
```

Si usas Python 3 mediante python.exe, cambia py -3 por python. Las rutas relativas de los argumentos se resuelven desde la carpeta del script.

En modo monocromo, cada bloque TCP contiene 16 320 bytes de video monob y 5 880 bytes de PCM estéreo de 16 bits little-endian, sin cabeceras. El BIN debe contener cuadros completos de 480 × 272. El formato raw solo permite comprobar el tamaño. El WAV debe contener al menos 1 470 muestras por canal por cuadro. Si sobra audio, se omite la cola. Los archivos suministrados producen 6 572 bloques y dejan 3 672 muestras por canal fuera del envío.

## En la placa

LwIP usa su API raw en el bucle principal y aplica contrapresión TCP cuando el anillo de SDRAM de 48 bloques se llena. El reproductor espera 12 bloques en monocromo o 36 en color antes de empezar. Si la conexión termina antes, reproduce los bloques disponibles. Si el búfer de color se vacía durante la reproducción, la imagen se mantiene y el audio se reanuda después de otra precarga. El contador audio_rebuffers registra esas pausas. Reproduce los bloques completos pendientes tras el FIN o un corte, descarta la fracción final y abre la siguiente sesión cuando termina de consumir el audio pendiente.

SAI2 transmite al WM8994 por DMA circular. Cada media transferencia equivale a 1 470 muestras estéreo y marca el comienzo del siguiente cuadro. LTDC publica el RGB565 preparado en el siguiente intervalo vertical. Los descriptores y búferes Ethernet y PCM están en SRAM no cacheable. Los framebuffers están en SDRAM cacheable y se limpian sus líneas de caché antes de entregarlos a LTDC.

Para verificar el hardware por etapas, observa badapple_stats en el depurador de CubeIDE:

1. **Enlace.** Comprueba que link_up pasa a 1 con el RJ45 conectado. Desde PowerShell, ejecuta `ping 192.168.4.20`.
2. **TCP.** Ejecuta `Test-NetConnection 192.168.4.20 -Port 5000`. Después, inicia el envío y comprueba que suben sessions y received_blocks. Una transferencia completa debe sumar 6 572 bloques recibidos.
3. **Audio.** Conecta auriculares al jack verde. Escucha ambos canales y comprueba que played_blocks aumenta y que audio_dma_errors y audio_underruns permanecen en cero en un enlace estable.
4. **Video y final.** Comprueba la polaridad y la sincronía con el audio, que displayed_frames sigue a played_blocks y que video_misses permanece en cero. Detén un envío en curso, deja drenar el búfer y vuelve a iniciar. dropped_partial_bytes cuenta los bytes descartados de bloques incompletos.

El firmware toma como referencia el ejemplo LwIP de la STM32746G-Discovery y el ejemplo de reproducción de audio de STM32CubeF7. [Ejemplo LwIP de la placa](https://github.com/STMicroelectronics/STM32CubeF7/tree/master/Projects/STM32746G-Discovery/Applications/LwIP/LwIP_HTTP_Server_Netconn_RTOS) · [Ejemplo de audio](https://github.com/STMicroelectronics/STM32CubeF7/tree/master/Projects/STM32746G-Discovery/Applications/Audio/Audio_playback_and_record)

## Otros videos a color

Desde la carpeta del proyecto, convierte cualquier archivo de video compatible con FFmpeg:

```powershell
py -3 .\convertir_video.py "C:\Users\USER\Downloads\bas\irsout.mp4"
```

Se necesitan ffmpeg y ffprobe en el PATH o sus ejecutables junto al script. El convertidor mantiene la relación de aspecto, completa los bordes en negro y ajusta el audio a la duración del video. Si el archivo no trae audio, genera silencio. Los archivos quedan en `videos\irsout\irsout.rgb8` y `videos\irsout\irsout.wav`. Puedes cambiar la carpeta base con `--salida`.

Abre la GUI y elige el archivo RGB8. Si el WAV está junto a él y tiene el mismo nombre, la GUI lo selecciona y usa el puerto 5001. Por consola:

```powershell
py -3 .\enviar_badapple.py --video ".\videos\irsout\irsout.rgb8" --wav ".\videos\irsout\irsout.wav"
```

Para reproducir RGB8 en la placa se requiere grabar el firmware actualizado. El puerto 5001 recibe bloques de 136 440 bytes, con 130 560 bytes de RGB332 y 5 880 bytes de PCM. Son 256 colores a 480 × 272 y 30 fps, con un caudal de datos de aproximadamente 32,75 Mbit/s. El STM32 convierte RGB332 a RGB565 para la LCD. Los archivos monob siguen usando el puerto 5000 y el mismo formato de siempre.
