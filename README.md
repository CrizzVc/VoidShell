# VoidShell

Aplicación nativa para Windows (**C++20 + Direct2D/DirectWrite + Win32 API**) que incrusta widgets interactivos directamente en la capa Z de los iconos del escritorio (`SHELLDLL_DefView` / `SysListView32`), comportándose como elementos de la cuadrícula sin tapar accesos directos ni aparecer en `Alt + Tab` o la barra de tareas.

## Arquitectura

1. **Ciclo de vida en la bandeja del sistema (`src/app/VoidShellApp.*`, `src/ui/TrayIcon.*`)**
   - El proceso se ancla a una ventana oculta y a un icono en el área de notificación / **iconos ocultos** (`Shell_NotifyIconW`).
   - Puedes **quitar todos los widgets** del escritorio y VoidShell seguirá abierto en la bandeja para volver a agregar o editar widgets cuando quieras.
   - Click izquierdo / doble click en el icono de bandeja abre el **Gestor de widgets**.
   - Click derecho ofrece acceso rápido a: *Abrir gestor*, *Agregar reloj*, *Reubicar iconos colisionando*, *Quitar todos los widgets* y *Salir*.
2. **Gestor de widgets (`src/ui/WidgetManagerWindow.*`)**
   - Navegación lateral con **`Home`**, **`Active Widgets`** (con contador de activos) y **`Settings`**.
   - **`Home`:** sección **Wallpapers** (fila de tarjetas grises placeholder) y sección **Widgets** (cuadrícula con los 4 diseños disponibles de reloj: `Minimal`, `Analógico`, `Split` y `Anillo`). Hacer click en uno lo agrega al escritorio y abre su vista de edición.
   - **`Active Widgets`:** cuadrícula con todos los widgets activos en el escritorio; al presionar cualquiera se abre su vista de edición con vista previa en vivo (`ClockWidget::DrawClockCard(...)`), selector de estilo, color de acento (6 tonos), slider de opacidad (`25%–96%`), tamaño (`2×2`, `3×2`, `4×2`), opciones (`24 h`, `Segundos`, `Fecha`), posiciones rápidas y botón para quitarlo.
   - **`Settings`:** información del escritorio/cuadrícula (`SHELLDLL_DefView`, tamaño de celda, iconos detectados, `AutoArrange`), acciones rápidas (*Reubicar iconos colisionando*, *Abrir carpeta de configuración*, *Quitar todos los widgets*, *Salir*).
   - Al cerrar el gestor (`X`), la ventana se oculta y la app continúa ejecutándose en la bandeja.
3. **Anclaje y colisiones (`src/core/DesktopHost.*`, `src/core/IconGridManager.*`, `src/core/WinEventWatcher.*`)**
   - Localiza `SHELLDLL_DefView` (`Progman` o `WorkerW`) y su hijo `SysListView32` (`FolderView`) y ancla cada widget con `SetParent(hwndWidget, hwndDefView)` para sobrevivir a `Win + D`.
   - Usa `OpenProcess`, `VirtualAllocEx` y `ReadProcessMemory` sobre `explorer.exe` (64 bits) junto con `LVM_GETITEMSPACING`, `LVM_GETITEMPOSITION` y `LVM_SETITEMPOSITION`.
   - Ejecuta una **pasada de colisiones unificada** protegiendo simultáneamente las celdas de todos los widgets activos.
   - Escucha `EVENT_OBJECT_LOCATIONCHANGE` con `SetWinEventHook` filtrado por el PID de `explorer.exe` y reancla widgets + icono de bandeja ante reinicios de `explorer.exe` (`TaskbarCreated`).
4. **Persistencia (`src/core/ConfigStore.*`)**
   - Guarda la lista de widgets activos (incluso si está vacía), su estilo, color, opacidad, tamaño y posición en `%APPDATA%\VoidShell\widgets.ini`.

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
