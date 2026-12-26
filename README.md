# VoidShell

Aplicación nativa para Windows (**C++20 + Direct2D/DirectWrite + Win32 API**) que incrusta widgets interactivos directamente en la capa Z de los iconos del escritorio (`SHELLDLL_DefView` / `SysListView32`), comportándose como elementos de la cuadrícula sin tapar accesos directos ni aparecer en `Alt + Tab` o la barra de tareas.

## Arquitectura implementada

1. **Anclaje en la capa Z del escritorio (`src/core/DesktopHost.*`)**
   - Localiza `SHELLDLL_DefView` dentro de `Progman` o dentro de ventanas top-level `WorkerW`, y obtiene su hijo `SysListView32` (`FolderView`).
   - Ancla la ventana del widget mediante `SetParent(hwndWidget, hwndDefView)` para que sobreviva a `Win + D` y permanezca debajo de todas las aplicaciones normales.
   - Reancla automáticamente si `explorer.exe` se reinicia (escucha el mensaje registrado `TaskbarCreated`).
2. **Estilos de ventana y renderizado (`src/ui/LayeredWidget.*`)**
   - Ventana `WS_POPUP` sin bordes con `WS_EX_LAYERED`, `WS_EX_TOOLWINDOW` y `WS_EX_NOACTIVATE`.
   - Renderizado Direct2D/DirectWrite sobre un DIB 32-bit BGRA premultiplicado presentado con `UpdateLayeredWindow` (`pptDst = nullptr` para que `SetWindowPos` controle las coordenadas relativas a `SHELLDLL_DefView`).
   - Soporte de arrastre con ajuste automático (snap) a la cuadrícula al soltar el widget.
3. **Gestión de colisiones en `SysListView32` (`src/core/IconGridManager.*`)**
   - Lee el espaciado de celda con `LVM_GETITEMSPACING` (`wParam = FALSE` para vista de iconos grandes del escritorio) e infiere el origen de la cuadrícula.
   - Usa `OpenProcess`, `VirtualAllocEx` y `ReadProcessMemory` sobre `explorer.exe` (64 bits) junto con `LVM_GETITEMPOSITION` para obtener las coordenadas `POINT` de cada icono.
   - Reubica iconos que intersecten con el `RECT` del widget hacia la celda libre más cercana mediante búsqueda BFS y `LVM_SETITEMPOSITION`, evitando superponer iconos entre sí.
   - Detecta si **Organizar iconos automáticamente** (`LVS_AUTOARRANGE`) está activo y muestra un aviso visual en el widget y en el menú contextual.
4. **Eventos en tiempo real (`src/core/WinEventWatcher.*`)**
   - Instala `SetWinEventHook` escuchando `EVENT_OBJECT_LOCATIONCHANGE` filtrado por el PID de `explorer.exe` y `SysListView32`.
   - Agrupa eventos mediante un temporizador de debounce (`60 ms`) para evitar reentrancia y consumo innecesario de CPU.
5. **Widget de prueba: Reloj `2x2` (`src/widgets/ClockWidget.*`)**
   - Tarjeta minimalista semitransparente con efecto hover/arrastre, hora, segundos con barra de progreso y fecha localizada.
   - **Click izquierdo:** alterna entre formato `24h` y `12h`.
   - **Arrastrar:** mueve y ajusta automáticamente a la cuadrícula, reubicando iconos si colisionan.
   - **Click derecho:** menú contextual (formato, reubicar iconos, posiciones rápidas, información de diagnóstico y salir).

## Compilación

Requisitos: Visual Studio 2022 (o Build Tools) con el workload de C++ y Windows 10/11 SDK.

```powershell
.\build.ps1
```

Esto genera `build\VoidShell.exe`.

## Diagnóstico de escritorio (solo lectura)

Para inspeccionar la jerarquía `Progman`/`WorkerW`/`SHELLDLL_DefView`/`SysListView32`, el PID de `explorer.exe`, el tamaño de celda y las posiciones de iconos sin modificar nada:

```powershell
.\build\VoidShell.exe --diagnose
```
