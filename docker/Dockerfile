# Compila e testa o ps5launcher. Use o build.ps1, que gera antes o .cache/sdk.tar
# (com "git archive", para preservar os symlinks do SDK).
FROM ubuntu:24.04 AS tools
RUN apt-get update && apt-get install -y --no-install-recommends \
      bash clang-18 lld-18 llvm-18 gcc libc6-dev make python3 && rm -rf /var/lib/apt/lists/*
WORKDIR /work

FROM tools AS sdk
ADD .cache/sdk.tar /src/sdk
RUN make -C /src/sdk DESTDIR=/opt/ps5-payload-sdk -j"$(nproc)" install && rm -rf /src/sdk
ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk

FROM sdk AS ps5
COPY Makefile ./
COPY src ./src
RUN make ps5

FROM tools AS unit
COPY Makefile ./
COPY src ./src
COPY tests ./tests
RUN make test-unit && touch /unit.ok

FROM tools AS api
COPY Makefile ./
COPY src ./src
COPY tests ./tests
RUN make test-api && touch /api.ok

# O ELF só é entregue se os dois conjuntos de testes passarem.
FROM scratch AS out
COPY --from=unit /unit.ok /build/unit.ok
COPY --from=api /api.ok /build/api.ok
COPY --from=ps5 /work/ps5launcher.elf /ps5launcher.elf
