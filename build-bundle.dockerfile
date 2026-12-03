# Minimal Debian-slim image with Pillow + LZ4 + ffmpeg for decrypting Fear & Hunger assets,
# pre-decoding hot textures to LZ4, optimizing OGG audio, and packing game.pak
FROM python:3.12-slim

RUN apt-get update && apt-get install -y --no-install-recommends ffmpeg \
 && rm -rf /var/lib/apt/lists/* \
 && pip install --no-cache-dir pillow lz4 numpy

WORKDIR /work
COPY tools/bundle.py /app/bundle.py

VOLUME ["/work/data", "/work/build"]

ENTRYPOINT ["python3", "/app/bundle.py"]
CMD ["--src", "/work/data/game/www", "--dst", "/work/build/data", "--pack", "/work/build/game.pak"]
