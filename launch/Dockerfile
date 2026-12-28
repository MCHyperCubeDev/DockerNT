# The kernel, the desktop's shell and its page; no file of Windows. scripts/build_package.sh makes the folder this is built from.
# The kernel looks up names with the C library of the system it was linked on, so this is that system.
FROM ubuntu:24.04
RUN apt-get update -q \
 && apt-get install -y -q --no-install-recommends ca-certificates python3 tzdata \
 && rm -rf /var/lib/apt/lists/* /var/cache/apt/* /var/log/*.log \
 && mkdir /data && chown 1000:1000 /data
COPY webnt /opt/webnt
ARG REVISION
ARG VERSION
LABEL org.opencontainers.image.title="dockerNT" \
      org.opencontainers.image.description="Runs the programs of a Windows 11 x64 of your own on Linux, and shows its desktop in the browser. No file of Windows is in it." \
      org.opencontainers.image.source="https://github.com/MCHyperCubeDev/DockerNT" \
      org.opencontainers.image.revision="$REVISION" \
      org.opencontainers.image.version="$VERSION" \
      org.opencontainers.image.licenses="GPL-3.0"
# A new volume gets the owner of this directory.
VOLUME /data
# A platform that runs images mounts its own folder there, which may be root's: entry.sh makes it ours, and goes on as user 1000.
# dockernt.sh and dockernt.ps1 start it as that user.
EXPOSE 8080
# Said in full: platforms with a program of their own instead of a container runtime may know neither "#!" nor a missing folder.
WORKDIR /
ENTRYPOINT ["/bin/bash", "/opt/webnt/entry.sh"]
CMD ["serve"]
