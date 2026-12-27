# The kernel, the desktop's shell and its page; no file of Windows. scripts/build_package.sh makes the folder this is built from.
# The kernel looks up names with the C library of the system it was linked on, so this is that system.
FROM ubuntu:24.04
RUN apt-get update -q \
 && apt-get install -y -q --no-install-recommends ca-certificates python3 tzdata \
 && rm -rf /var/lib/apt/lists/* /var/cache/apt/* /var/log/*.log \
 && mkdir /data && chown 1000:1000 /data
COPY webnt /opt/webnt
# A new volume gets the owner of this directory.
VOLUME /data
USER 1000:1000
EXPOSE 8080
ENTRYPOINT ["/opt/webnt/entry.sh"]
CMD ["run"]
