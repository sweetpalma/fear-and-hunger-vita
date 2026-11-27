# Minimal Alpine image for decrypting Fear & Hunger assets and packing game.pak
FROM python:3.12-alpine

WORKDIR /work
COPY tools/bundle.py /app/bundle.py

VOLUME ["/work/data", "/work/build"]

ENTRYPOINT ["python3", "/app/bundle.py"]
CMD ["--src", "/work/data/game/www", "--dst", "/work/build/gamedata", "--pack", "/work/build/game.pak"]
