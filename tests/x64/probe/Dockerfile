# Says what a platform lets an image do, where webnt itself ends without a word. Built on what runs there; Ubuntu, which webnt is
# built on, is in /ubuntu to be tried in several ways. The image webnt has to be there.
FROM ubuntu:24.04 AS ubuntu
# scripts/check_image.py would take what is in these for keys: one tests itself with some, the other only has such letters.
RUN rm -f /usr/lib/x86_64-linux-gnu/libgnutls* /usr/lib/x86_64-linux-gnu/libunistring*

FROM alpine:3.22
COPY --from=ubuntu / /ubuntu
COPY --from=webnt /opt/webnt /opt/webnt
COPY probe.sh /probe.sh
RUN mkdir -p /data && ln -s ubuntu/usr/lib64 /lib64
EXPOSE 8080
ENTRYPOINT ["/bin/sh", "/probe.sh"]
