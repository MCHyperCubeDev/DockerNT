# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · [日本語](ja.md) · [한국어](ko.md) · **Español** · [Русский](ru.md)

**Programas de Windows 11 en Linux x64, sin máquina virtual y con el escritorio en el navegador.**

dockerNT es un núcleo NT en modo usuario: responde a las llamadas al sistema de las propias DLL de Windows, y los programas x64 sin modificar se ejecutan directamente en el procesador.

![Barra de tareas e Inicio](../images/desktop.jpg)

## Características

- **Sin máquina virtual.** Sin KVM, sin `--privileged`, sin root: basta un contenedor normal. Ejecuta programas de 64 y 32 bits.
- **Tres formas de ejecutarlo.** En Docker, directamente en Linux o WSL 2, o en una nube que acepte imágenes de contenedor.
- **Barra de tareas e Inicio de Windows 11** en la página, con vistas previas. Sonido, pantalla completa y un escritorio que sigue el tamaño y la nitidez de tu pantalla.
- **Una pestaña por programa.** Cada programa puede tener su pestaña e instalarse desde el navegador como aplicación.
- **Móviles y tabletas.** Multitáctil de hasta diez dedos y una bola flotante con teclado táctil, conexión, GPU y consumo de datos.
- **Pensado para redes lentas.** El navegador decodifica el vídeo y compone las ventanas arrastradas; sonido y entrada tienen conexión propia, por UDP si es posible.
- **Dibuja tu tarjeta gráfica.** Los programas Direct3D 11, como Edge y Chrome, pueden usar por WebGPU la GPU del dispositivo que abre la página.
- **Modo público.** Desactivado al principio: cuando todos se van, Windows vuelve a como estaba.
- **Tres orígenes de Windows.** La descarga de Microsoft, el Windows de tu equipo (solo se lee) o tu archivo ISO, ESD o WIM.
- **No incluye archivos de Microsoft.** Necesitas una licencia de Windows 11.

**En la versión de desarrollo, para la próxima publicación:** página de ajustes, relé TURN y elección entre UDP y TCP, menos calidad antes que menos fotogramas en redes débiles, y órdenes de dibujo como experimento.

| Una pestaña por programa | Ajustes (próxima versión) |
| --- | --- |
| ![Una pestaña por programa](../images/programs.jpg) | ![Ajustes (próxima versión)](../images/settings.jpg) |

| Edge | Bola flotante |
| --- | --- |
| ![Edge](../images/edge.jpg) | <img src="../images/ball.jpg" alt="Bola flotante" width="220"> |

Probado hasta ahora: Edge, Chrome, Explorador, Bloc de notas, Administrador de tareas, `cmd.exe`

## Instalación

Necesitas un procesador x64, 4 GB de memoria y unos 15 GB libres. Descarga `dockernt-1.0.1-x64.zip` de las [versiones publicadas](https://github.com/MCHyperCubeDev/DockerNT/releases) y descomprímelo.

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
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.1
```

Después abre <http://127.0.0.1:8080>.

### Plataformas en la nube, como Altare

| Campo | Valor |
| --- | --- |
| Imagen | `ghcr.io/mchypercubedev/dockernt:1.0.1` |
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

- No hay aplicaciones de la Store, y Direct3D 12 no usa la tarjeta gráfica; la grabación de sonido queda en silencio.
- El dibujo por WebGPU se prueba con un adaptador por software; en tarjetas reales y móviles se ha probado poco.
- En 1.0.1 el vídeo puede ir a saltos cuando se usa UDP: añade `?udp=0` a la dirección.
- Dentro no se imponen los límites de seguridad propios de Windows, como los permisos de archivos. No abras nada en lo que no confíes. Sin Docker, los programas pueden acceder a tus archivos; con Docker, solo a los del contenedor.

## Recomendado: WinUIonWeb

Las páginas de dockerNT (inicio de sesión, instalación, ajustes y bola flotante) están hechas con [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb), de Furry-Xiyi: controles WinUI 3 para Vue en la web, con acrílico y licencia MIT. Si quieres que tu aplicación web se sienta como Windows 11, pruébalo y dale una estrella.

## Más

[Compilación y detalles](../run-x64.md) · [Arquitectura](../architecture.md) · [Hoja de ruta](../webnt-roadmap.md) · [Informar de un problema](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT, llamado WebNT antes de la 1.0, deriva de [PocketNT](../pocketnt.md), que ejecuta programas de Windows en Android. Licencia: [GPL-3.0](../../LICENSE). No está afiliado a Docker, Inc. ni a Microsoft.
