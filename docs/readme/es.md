<img src="../../web/desktop/apps-512.png" width="96" height="96" alt="El icono de dockerNT">

# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · [日本語](ja.md) · [한국어](ko.md) · **Español** · [Русский](ru.md)

**Ejecuta programas de Windows 11 en Linux x64, sin máquina virtual, y usa el escritorio en el navegador.**

dockerNT es un núcleo NT en modo usuario. Carga programas de Windows sin modificar y las DLL de Microsoft en procesos normales de Linux, donde el código x64 se ejecuta directamente en el procesador, y responde a sus llamadas al sistema. No hay máquina virtual. Los programas de 32 bits también funcionan.

**Novedades de la 1.0.3**: carpeta compartida en la bola flotante, ratón en juegos 3D y sonido por su propia vía UDP; corrige el silencio a través de un relé, páginas en negro y cortes al desplazar. Lo que viene después ya está en la imagen `trial` y en estas capturas: elegir también la vía de la imagen, Google Maps se dibuja y la imagen llega más uniforme.

![El menú Inicio y la barra de tareas](../images/desktop.jpg)

| De dónde viene Windows | La bola flotante |
| --- | --- |
| ![De dónde viene Windows](../images/setup.jpg) | <img src="../images/ball.jpg" alt="La bola flotante" width="260"> |

| Lista de programas | Un programa en su pestaña |
| --- | --- |
| ![Lista de programas](../images/programs.jpg) | ![Un programa en su pestaña](../images/tab.jpg) |

| Ajustes | Acceso |
| --- | --- |
| ![Ajustes](../images/settings.jpg) | ![Acceso](../images/login.jpg) |

| Vistas previas de ventanas | Administrador de tareas |
| --- | --- |
| ![Vistas previas de ventanas](../images/preview.jpg) | ![Administrador de tareas](../images/taskmgr.jpg) |

| Carpeta compartida | Google Chrome |
| --- | --- |
| ![Carpeta compartida](../images/files.jpg) | ![Google Chrome](../images/chrome.jpg) |

<img src="../images/phone.jpg" alt="El escritorio en un teléfono" width="300">

[Versiones](https://github.com/MCHyperCubeDev/DockerNT/releases) · [Imagen de contenedor](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [Todos los detalles (en inglés)](../run-x64.md) · [Informar de un problema](https://github.com/MCHyperCubeDev/DockerNT/issues)

Las capturas son del código más reciente: el escritorio es un Windows 11 26H2 real en inglés en una máquina de pruebas de GitHub; acceso, instalación, ajustes y bola son las propias páginas, con un escritorio simulado.

## Estado

dockerNT es joven y muchos programas aún no arrancan. Cada versión se prueba automáticamente con un Windows 11 26H2 real en inglés y chino. En teléfonos y tarjetas gráficas reales se ha probado poco, así que ahí [tu informe](https://github.com/MCHyperCubeDev/DockerNT/issues) es lo que más ayuda.

| Área | Funciona hoy |
| --- | --- |
| Formas de ejecutar | Docker, directamente en Linux o WSL 2, o una nube que acepte imágenes de contenedor |
| Windows | Descargado de Microsoft, tomado del Windows de tu equipo (solo lectura) o de tu archivo ISO, ESD o WIM |
| Escritorio | Iconos, fondo, ventanas, portapapeles; tamaño y nitidez según tu pantalla |
| Shell | Barra de tareas e Inicio de Windows 11 en la página, con búsqueda y vistas previas, hechos con WinUIonWeb |
| Pestañas | Una pestaña por programa, instalable como aplicación |
| Teléfonos | Multitáctil de diez dedos, teclado táctil y bola con conexión, GPU y datos |
| Archivos | Carpeta compartida: sube desde la página, o arrastra a Descargas en Windows y bájalo desde la página |
| Programas | Microsoft Edge, Google Chrome, Explorador, Bloc de notas, Administrador de tareas, Editor del Registro, `cmd.exe` |
| 32 bits | Con la parte de 32 bits de Windows, preparada sola |
| Gráficos | Direct3D 11 en la tarjeta del dispositivo del navegador mediante WebGPU; si no, en el procesador |
| Sonido | Se oye en el navegador; la grabación es silencio |
| Red | UDP directo o por relé TURN, si no TCP; en redes débiles baja la calidad antes que los fotogramas |
| Uso compartido | Contraseña y modo público (desactivado al principio) que restaura Windows cuando todos se han ido |

Ejecuta programas x64 y x86 de 32 bits. Los programas ARM64 no funcionan.

No compatible: apps de la Tienda, Direct3D 12 en la tarjeta, impresión y grabación.

**Sobre la seguridad.** Los límites propios de Windows, como los permisos de archivos, no se imponen dentro. No abras nada en lo que no confíes. En ejecución directa los programas alcanzan tus archivos; en Docker solo los del contenedor. Publica la página solo por HTTPS.

## Instalación

Necesitas un procesador x64, 4 GB de memoria, unos 15 GB libres y una licencia de Windows 11. Sin máquina virtual ni `--privileged`.

1. Descarga `dockernt-1.0.3-x64.zip` desde las [versiones](https://github.com/MCHyperCubeDev/DockerNT/releases) y descomprímelo.
2. En Windows inicia [Docker Desktop](https://www.docker.com/products/docker-desktop/) (o ejecuta `wsl --install -d Ubuntu-24.04` como administrador) y haz doble clic en `dockernt.cmd`. Se abre el navegador; la contraseña está en la ventana.
3. Elige de dónde viene Windows y acepta las condiciones de Microsoft. Ni el zip ni la imagen llevan archivos de Windows. El escritorio aparece solo.

En Linux (Ubuntu 24.04):

```sh
bash dockernt.sh            # usa Docker si está en marcha
bash dockernt.sh --direct   # sin Docker
```

Solo con Docker; después abre <http://127.0.0.1:8080>:

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

En una nube como Altare: imagen `ghcr.io/mchypercubedev/dockernt:1.0.3`, puerto `8080` (HTTP y WebSocket), carpeta de datos `/data` (15 GB), 4 GB de memoria, sin orden de inicio. Define `DOCKERNT_PASSWORD` (12 caracteres o más, no solo cifras, al menos 6 distintos) y `TZ`, por ejemplo `Europe/Madrid`.

[Instalación detallada (en inglés)](../run-x64.md)

## Uso

Un toque es un clic, mantener es clic derecho, un dedo desplaza y dos amplían. La bola del borde abre lo demás: fotogramas, latencia, las vías de imagen, sonido y entrada, datos, si dibuja la tarjeta, teclado táctil, carpeta compartida, pantalla completa, modo pestañas y ajustes.

Las otras órdenes son `stop`, `reinstall` y `uninstall`, por ejemplo `dockernt.cmd stop`. Para actualizar, descomprime la versión nueva sobre la antigua o cambia la etiqueta de la imagen; tu Windows se conserva.

## Cómo funciona

![Arquitectura de dockerNT: programas sin modificar; DLL de Windows; llamadas al sistema capturadas con seccomp; núcleo, controladores y shell de dockerNT; Linux y el navegador](../images/dockernt-architecture.svg)

- **Carga.** dockerNT mapea `ntdll.dll` y el programa, prepara lo que prepararía Windows y deja el resto al cargador de Microsoft.
- **Llamadas al sistema.** Un filtro seccomp las captura y dockerNT las atiende. Los números se leen de las DLL al arrancar, así que no depende de una compilación concreta.
- **Procesos.** Cada proceso de Windows es un proceso de Linux. Las ventanas y objetos compartidos están en memoria que todos mapean.
- **Shell.** Los iconos y las ventanas de carpetas son código de Microsoft; la barra de tareas e Inicio son una página web de dockerNT.
- **Gráficos.** El runtime Direct3D carga el controlador de pantalla de dockerNT, que dibuja con WebGPU en el navegador. Sin él dibuja el renderizador por software de Microsoft.
- **Imagen y sonido.** El navegador muestra lo que cambió, decodifica el vídeo y mueve las ventanas arrastradas.

[Arquitectura](../architecture.md)

## Documentación

- [Todos los detalles (en inglés)](../run-x64.md): todas las formas de ejecutarlo, ajustes y problemas
- [Arquitectura](../architecture.md): cómo funciona cada parte
- [Desarrollo](../run-x64.md#build): compilar, depurar, probar
- [Hoja de ruta](../webnt-roadmap.md): lo hecho y lo que viene
- [Historial](https://github.com/MCHyperCubeDev/DockerNT/releases): qué trajo cada versión
- [PocketNT](../pocketnt.md): el proyecto del que viene dockerNT

## Sala limpia

dockerNT es el trabajo original de PocketNT y nuestros cambios, escrito a partir de documentación pública, disposiciones de estructuras públicas y la observación de lo que piden los programas de Windows. No contiene código ni archivos de Microsoft.

## Agradecimientos

A [PocketNT](https://github.com/everettjf/PocketNT), de everettjf, que ejecuta programas de Windows en Android. dockerNT está construido sobre él.

A [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb), de Furry-Xiyi: controles WinUI 3 con acrílico para Vue en la web, con licencia MIT. Las páginas de dockerNT están hechas con él. Si quieres que tu aplicación web se vea como Windows 11, te lo recomendamos: pruébalo y dale una estrella.

## Licencia

[GPL-3.0](../../LICENSE), con los [términos adicionales](../../ADDITIONAL-TERMS.md) de PocketNT sobre su nombre e icono. Puedes usar, estudiar, cambiar y compartir dockerNT; lo que distribuyas basado en él debe llevar la misma licencia y su código. La licencia cubre solo dockerNT; Windows y tus programas tienen las suyas.

### Nombre e icono

dockerNT, llamado WebNT antes de la 1.0, es una versión modificada de PocketNT con nombre e icono propios. Es un proyecto independiente, sin relación con PocketNT, Docker, Inc. ni Microsoft. Windows es una marca de Microsoft.
