FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl python3 python3-pil procps libstdc++6 && rm -rf /var/lib/apt/lists/*
WORKDIR /opt/webnt
COPY build/ build/
COPY scripts/ scripts/
COPY web/ web/
COPY docker-entrypoint.sh ./
RUN chmod +x docker-entrypoint.sh && useradd -m -u 10001 -s /bin/bash webnt && install -d -o webnt -g webnt /data
USER webnt
VOLUME ["/data"]
EXPOSE 8080
ENTRYPOINT ["/opt/webnt/docker-entrypoint.sh"]
