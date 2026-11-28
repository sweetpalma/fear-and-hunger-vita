# Minimal Debian-slim image with Pillow + LZ4 for decrypting Fear & Hunger assets,
# pre-decoding hot textures to LZ4 .fhtex, and packing game.pak
FROM python:3.12-slim

RUN pip install --no-cache-dir pillow lz4 numpy

WORKDIR /work
COPY tools/bundle.py /app/bundle.py

VOLUME ["/work/data", "/work/build"]

ENTRYPOINT ["python3", "/app/bundle.py"]
CMD ["--src", "/work/data/game/www", "--dst", "/work/build/gamedata", "--pack", "/work/build/game.pak"]
