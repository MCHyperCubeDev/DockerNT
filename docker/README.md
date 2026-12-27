# Experimental WebNT Docker runtime

The image contains only WebNT's own Linux runtime, shell, drivers, scripts and desktop gateway. Installation files from Windows are NEVER included in or uploaded with the image. Use a dedicated, trusted AMD64 Linux host and an appropriate Windows license. This is not a production isolation boundary.

Compile using the existing x64 kernel/shell/driver scripts, then run `scripts/build_webnt_docker.sh webnt:local`. The GitHub Docker workflow tests a genuine Windows session in the image with a mounted external Windows root. It tests the default Docker restrictions first and diagnoses whether extra process-tracing permissions are necessary.

First launch on an isolated host with a certificate mounted as `/tls/fullchain.pem` and `/tls/privkey.pem`:

```sh
docker run --rm --init --name webnt \
  -p 127.0.0.1:8080:8080 \
  -v webnt-data:/data -v /path/to/tls:/tls:ro \
  -e WEBNT_DOWNLOAD_WINDOWS=1 -e WEBNT_PASSWORD \
  webnt:local --host 0.0.0.0 --port 8080 --cert /tls/fullchain.pem --key /tls/privkey.pem
```

Set a strong `WEBNT_PASSWORD` securely before launch. The gateway requires TLS on non-loopback interfaces. Tunnel the published loopback port through SSH to your workstation. Do not expose the gateway or grant broad host capabilities to untrusted Windows applications. Use the smallest capability set demonstrated by CI, not privileged mode, host networking, or a host PID namespace.

A managed app/container host such as Altare may not allow the process access WebNT requires. The Docker test establishes runtime feasibility only, not compatibility with any particular managed provider.
