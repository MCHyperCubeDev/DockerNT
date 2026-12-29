# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · [日本語](ja.md) · [한국어](ko.md) · **Español** · [Русский](ru.md)

**Programas de Windows 11 en Linux x64, sin máquina virtual y con el escritorio en el navegador.**

dockerNT es un núcleo NT en modo usuario: responde a las llamadas al sistema de las propias DLL de Windows, y los programas x64 sin modificar se ejecutan directamente en el procesador.

![Administrador de tareas y Explorador en el escritorio](../images/desktop.jpg)

## Características

- **Sin máquina virtual.** Ni KVM, ni `--privileged`, ni root: basta un contenedor normal.
- **Tres formas de ejecutarlo.** En Docker, directamente en Linux o WSL 2, o en una plataforma en la nube que acepte una imagen de contenedor.
- **Todo en el navegador.** Instalación, escritorio, sonido y pantalla completa; el escritorio se adapta al tamaño de la ventana.
- **Dibuja tu tarjeta gráfica.** Los programas que usan Direct3D 11, como Edge y Chrome, pueden dibujar mediante WebGPU con la tarjeta del equipo que tiene abierta la página. Sin WebGPU dibuja el procesador.
- **Tres orígenes de Windows.** La descarga de Microsoft, el Windows de tu equipo (solo se lee) o tu propio archivo ISO, ESD o WIM.
- **No incluye archivos de Microsoft.** Necesitas una licencia de Windows 11.

| Edge | |
| --- | --- |
| ![Microsoft Edge muestra una página](../images/edge.jpg) | Probado hasta ahora: Edge, Chrome, Explorador, Bloc de notas, Administrador de tareas, `cmd.exe` |

## Instalación

Necesitas un procesador x64, 4 GB de memoria y unos 15 GB libres. Descarga `dockernt-1.0.0-x64.zip` de las [versiones publicadas](https://github.com/MCHyperCubeDev/DockerNT/releases) y descomprímelo.

### Windows

1. Inicia [Docker Desktop](https://www.docker.com/products/docker-desktop/). Si no tienes Docker, ejecuta `wsl --install -d Ubuntu-24.04` como administrador.
2. Haz doble clic en `dockernt.cmd`. Se abre el navegador; la contraseña aparece en la ventana de inicio.
3. Elige de dónde viene Windows. El escritorio aparece solo cuando termina la instalación.

### Linux (Ubuntu 24.04)

```sh
bash dockernt.sh            # usa Docker si está en marcha
bash dockernt.sh --direct   # sin Docker
```

### Solo con Docker, sin el zip

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.0
```

Después abre <http://127.0.0.1:8080>.

### Plataformas en la nube, como Altare

| Campo | Valor |
| --- | --- |
| Imagen | `ghcr.io/mchypercubedev/dockernt:1.0.0` |
| Puerto | `8080` (HTTP y WebSocket) |
| Carpeta de datos | `/data`, 15 GB |
| Memoria | 4 GB |
| Comando de inicio | vacío |
| `DOCKERNT_PASSWORD` | 12 caracteres o más, no solo cifras, al menos 6 distintos |
| `TZ` | tu zona horaria, por ejemplo `Europe/Madrid`; si falta, UTC |

Abre la dirección de la aplicación, inicia sesión y elige la descarga. Si el arranque falla, la página dice por qué. Publica la página solo por HTTPS.

## Uso

- Los otros comandos son `stop` (detener), `reinstall` (reinstalar) y `uninstall` (eliminar), por ejemplo `dockernt.cmd stop`.
- **Actualizar:** cierra la ventana de inicio, descomprime la nueva versión sobre la carpeta anterior e iníciala de nuevo. En una plataforma, cambia la etiqueta de la imagen. Tu Windows se conserva.
- **¿Se usa la GPU?** Haz clic en la bola del lateral de la página: el panel que se abre lo indica. O abre `edge://gpu` en el Edge del escritorio: `dockerNT Graphics` es tu tarjeta; `Microsoft Basic Render Driver` o “Software only”, el procesador. Reinicia Edge tras cada cambio; `?gpu=0` al final de la dirección la desactiva.

[Todos los detalles (en inglés)](../run-x64.md)

## Límites

- No hay programas de 32 bits ni aplicaciones de la Store, y Direct3D 12 no usa la tarjeta gráfica; la grabación de sonido queda en silencio.
- El dibujo mediante WebGPU solo se ha probado con un adaptador por software, aún no con tarjetas reales.
- Dentro no se imponen los límites de seguridad propios de Windows, como los permisos de archivos. No abras nada en lo que no confíes. Sin Docker, los programas pueden acceder a tus archivos; con Docker, solo a los del contenedor.

## Más

[Compilación y detalles](../run-x64.md) · [Arquitectura](../architecture.md) · [Hoja de ruta](../webnt-roadmap.md) · [Informar de un problema](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT, llamado WebNT antes de la 1.0, deriva de [PocketNT](../pocketnt.md), que ejecuta programas de Windows en Android. Licencia: [GPL-3.0](../../LICENSE). No está afiliado a Docker, Inc. ni a Microsoft.
