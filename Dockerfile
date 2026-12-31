FROM debian:bookworm-slim

ENV DEBIAN_FRONTEND=noninteractive
ENV PYTHONDONTWRITEBYTECODE=1
ENV PYTHONUNBUFFERED=1

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    git \
    python3 \
    python3-pip \
    python3-venv \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . /app

RUN sed -i 's/\<unix\>/unixTime/g' src/engine/until.cpp

RUN cmake -S . -B build -DRBXENV_PUBLISH=OFF -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build --target rbxenv -j2 \
    && find build -type f -name rbxenv -executable -exec install -m 755 {} /usr/local/bin/rbxenv \; \
    && test -x /usr/local/bin/rbxenv

RUN python3 -m venv /opt/venv
ENV PATH="/opt/venv/bin:${PATH}"
RUN pip install --no-cache-dir -r requirements.txt

RUN useradd --system --create-home --uid 10001 appuser
USER appuser

ENV PORT=8080
EXPOSE 8080
CMD ["gunicorn", "--bind", "0.0.0.0:8080", "--workers", "1", "--threads", "4", "--timeout", "660", "api:app"]
