# VoidShell

<img width="1919" height="1079" alt="Captura de pantalla 2026-12-30 152623" src="https://github.com/user-attachments/assets/79504e94-8348-4a7e-9b58-cf154c88080d" />

<img width="1600" height="899" alt="image" src="https://github.com/user-attachments/assets/9a5d3cbd-42cd-4114-b6c2-b20474afaa6a" />

<img width="1919" height="1079" alt="image" src="https://github.com/user-attachments/assets/d6d213e6-c7c0-4c19-aa39-d9ae50b7c7e6" />

<img width="1600" height="899" alt="image" src="https://github.com/user-attachments/assets/342f5578-0fd6-4940-ba4d-585da992dcd8" />

<img width="1919" height="1079" alt="image" src="https://github.com/user-attachments/assets/562a1017-4b7f-44ef-8816-15faeb8b4684" />


Aplicación nativa para Windows (**C++20 + Direct2D/DirectWrite + Win32 API**) que incrusta widgets interactivos directamente en la capa Z de los iconos del escritorio (`SHELLDLL_DefView` / `SysListView32`), comportándose como elementos de la cuadrícula sin tapar accesos directos ni aparecer en `Alt + Tab` o la barra de tareas.

## Arquitectura

1. **Ciclo de vida en la bandeja del sistema (`src/app/VoidShellApp.*`, `src/ui/TrayIcon.*`)**
   - El proceso se ancla a una ventana oculta y a un icono en el área de notificación / **iconos ocultos** (`Shell_NotifyIconW`).
   - Puedes **quitar todos los widgets** del escritorio y VoidShell seguirá abierto en la bandeja para volver a agregar o editar widgets cuando quieras.
   - Click izquierdo / doble click en el icono de bandeja abre el **Gestor de widgets**.
   - Click derecho ofrece acceso rápido a: *Abrir gestor*, *Agregar reloj*, *Agregar reproductor de música*, *Agregar imagen...*, *Agregar App vacío*, *Reubicar iconos colisionando*, *Quitar todos los widgets* y *Salir*.
2. **Gestor de widgets (`src/ui/WidgetManagerWindow.*`)**
   - Navegación lateral con **`Home`**, **`Active Widgets`** (con contador de activos) y **`Settings`**.
   - **`Home`:** sección **Wallpapers** (fila de tarjetas grises placeholder) y sección **Widgets** (tarjeta destacada del **Reproductor de Música** + diseños de reloj: `Minimal`, `Analógico`, `Split`, `Anillo` y `Split XL`, tarjetas de **Imagen personalizada**, **Calendario** y **Acceso directo**). Hacer click en uno lo agrega al escritorio; App se coloca vacío y permite elegir la aplicación más tarde.
   - **`Active Widgets`:** cuadrícula con todos los widgets activos en el escritorio; al presionar cualquiera se abre su vista de edición con vista previa en vivo, slider de opacidad (`25%–96%`), tamaño en cuadrícula, posiciones rápidas y botón para quitarlo. Los reproductores de música admiten tamaños `5×1`, `3×2`, `4×2`, `5×2` y `6×2`; `Split XL` también admite `6×2`. Los relojes admiten tamaños `3×1`, `2×2`, `3×2` y `4×2`, además de elegir cualquier color principal. `Split XL` muestra la hora sin segundos, ajusta la tipografía al espacio disponible y permite elegir familia y tamaño de fuente, fondo, borde y grosor del borde. En tamaño `2×2`, presenta horas y minutos en vertical. El calendario muestra el mes local, permite navegar con flechas, elegir el color de fuente y ofrece fondo opcional con color y opacidad editables; sus tonos atenuados se derivan de la fuente elegida y el borde se puede ocultar. El widget **App** es cuadrado y ocupa `1×1`: al soltar un `.lnk` guarda el destino, argumentos y directorio de trabajo para abrir la aplicación sin necesitar el archivo de acceso directo; extrae el icono del acceso directo o del ejecutable, y permite sustituirlo por una imagen PNG/JPG/JPEG, ocultar el fondo y cambiar su color.
   - **`Settings`:** información del escritorio/cuadrícula (`SHELLDLL_DefView`, tamaño de celda, iconos detectados, `AutoArrange`), acciones rápidas (*Reubicar iconos colisionando*, *Abrir carpeta de configuración*, *Quitar todos los widgets*, *Salir*).
   - Al cerrar el gestor (`X`), la ventana se oculta y la app continúa ejecutándose en la bandeja.
3. **Reproductor de música en tiempo real (`src/core/MediaMonitor.*`, `src/widgets/MusicWidget.*`)**
   - Usa la API nativa **WinRT GSMTC** (`GlobalSystemMediaTransportControlsSessionManager`) en un hilo MTA dedicado para detectar automáticamente **Spotify, YouTube Music, Chrome/Edge, Apple Music, VLC**, etc.
   - Decodifica la carátula del álbum con **WIC** (`IWICImagingFactory`) a `BGRA` premultiplicado y la renderiza en caché como `ID2D1Bitmap`.
   - Controles interactivos: **Anterior**, **Play/Pause**, **Siguiente**, **seek** en la barra de progreso e icono de salida de audio (`ms-settings:sound`), más indicador animado de 5 puntos/barras cuando está reproduciendo. Estilo neutro, sin color de acento.
4. **Anclaje y colisiones (`src/core/DesktopHost.*`, `src/core/IconGridManager.*`, `src/core/WinEventWatcher.*`)**
   - Localiza `SHELLDLL_DefView` (`Progman` o `WorkerW`) y su hijo `SysListView32` (`FolderView`) y ancla cada widget con `SetParent(hwndWidget, hwndDefView)` para sobrevivir a `Win + D`.
   - Usa `OpenProcess`, `VirtualAllocEx` y `ReadProcessMemory` sobre `explorer.exe` (64 bits) junto con `LVM_GETITEMSPACING`, `LVM_GETITEMPOSITION` y `LVM_SETITEMPOSITION`.
   - Ejecuta una **pasada de colisiones unificada** protegiendo simultáneamente las celdas de todos los widgets activos.
   - Escucha `EVENT_OBJECT_LOCATIONCHANGE` con `SetWinEventHook` filtrado por el PID de `explorer.exe` y reancla widgets + icono de bandeja ante reinicios de `explorer.exe` (`TaskbarCreated`).
5. **Calendario mensual (`src/widgets/CalendarWidget.*`)**
   - Muestra el mes local de lunes a domingo, resalta el día actual y permite avanzar o retroceder con las flechas. Su fuente y fondo se pueden personalizar desde el gestor; los tonos atenuados se calculan a partir del color de fuente.
6. **Widget de imagen personalizable (`src/widgets/ImageWidget.*`)**
   - Carga imágenes locales (PNG, JPG, BMP, WEBP, GIF, TIFF, ICO...) con **WIC** y las dibuja en la tarjeta con `ID2D1Bitmap`, admitiendo ajustes **Cubrir**, **Contener** y **Estirar**.
   - Ocupa de **2×2 a 10×4 casillas** (2–10 columnas y 2–4 filas, independientes), con opacidad editable, selección de archivo, arrastrar-y-soltar una imagen sobre el widget y menú contextual. Sin color de acento.
7. **Widget de acceso directo (`src/widgets/AppWidget.*`)**
   - Ocupa una celda cuadrada (`1×1`) con esquinas muy redondeadas, fondo opcional, sin borde por defecto y un icono centrado. Puede agregarse vacío desde el gestor o la bandeja y configurarse luego; acepta accesos directos `.lnk` o ejecutables `.exe` mediante arrastrar-y-soltar o el menú contextual.
   - Resuelve y guarda el ejecutable destino, argumentos y directorio de trabajo; el widget abre ese destino al pulsarlo. Extrae el icono original con fallback al icono del ejecutable y también acepta iconos personalizados PNG, JPG y JPEG con ajuste **Cubrir**, **Contener** o **Estirar**; ofrece además una opción independiente para mostrarlos centrados y reducidos. El color de fondo es configurable y se persiste.
8. **Persistencia (`src/core/ConfigStore.*`)**
   - Guarda la lista de widgets activos (incluso si está vacía), su estilo, color, opacidad, tamaño y posición en `%APPDATA%\VoidShell\widgets.ini`. Los `widgets.ini` anteriores siguen cargando sin cambios.
9. **Diseños de escritorio**
   - La pestaña **Desktops** permite guardar la configuración actual con sus imágenes, aplicar un diseño guardado, borrarlo e importar/exportar paquetes `.rar`. Los archivos propios se guardan en `%APPDATA%\VoidShell\desktops`.
   - Para crear o extraer paquetes `.rar` se requiere WinRAR/RAR instalado y `Rar.exe` disponible en `PATH` o en la carpeta de instalación de WinRAR. Los paquetes llevan las imágenes usadas por widgets de imagen e iconos personalizados; los accesos directos siguen apuntando a las aplicaciones originales instaladas en el equipo.

## Compilación

Requisitos: Visual Studio 2022 (o Build Tools) con el workload de C++ y Windows 10/11 SDK.

```powershell
.\build.ps1
```

Esto genera `build\VoidShell.exe`.

## Diagnóstico de escritorio (solo lectura)

```powershell
.\build\VoidShell.exe --diagnose
```

## VoidShell Wallpapers

Ejecuta `build\VoidShell.exe --wallpapers` para abrir la carpeta de fondos del gestor. Usa la rueda o las flechas para previsualizar, Enter para aplicar y Esc para salir. «Elegir carpeta» guarda la ruta para ambas vistas.

Después de compilar, registra el acceso para el usuario actual desde Windows PowerShell.

- `.\wallpapers-menu.ps1 -Classic` agrega el comando a «Mostrar más opciones» en el escritorio.
- `.\wallpapers-menu.ps1` registra la extensión del menú principal en Windows 11 22H2 o posterior si el equipo admite el registro de paquetes de desarrollo sin firmar. Mantén la carpeta de compilación en su ubicación mientras esté registrada.
- `.\wallpapers-menu.ps1 -Remove` elimina el acceso antes de mover o borrar la compilación.
