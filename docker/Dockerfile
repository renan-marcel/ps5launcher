# Compila e testa o ps5launcher (C + Rust ps5-mcp-core para /mcp nativo no PS5).
# Use o build.ps1, que gera antes o .cache/sdk.tar (com "git archive", para preservar symlinks do SDK).
FROM ubuntu:24.04 AS tools
RUN apt-get update && apt-get install -y --no-install-recommends \
      bash ca-certificates clang-18 lld-18 llvm-18 gcc git libc6-dev make python3 && \
    rm -rf /var/lib/apt/lists/*
WORKDIR /work

FROM rust:1.91-slim-trixie AS rust-bridge
RUN rustup target add x86_64-unknown-freebsd && \
    apt-get update && apt-get install -y --no-install-recommends ca-certificates git && \
    rm -rf /var/lib/apt/lists/*
WORKDIR /rust
COPY rust/mcp_bridge ./mcp_bridge
RUN RUSTFLAGS="-D warnings -C relocation-model=pic -C force-unwind-tables=yes" \
      cargo build --manifest-path mcp_bridge/Cargo.toml --release --target x86_64-unknown-freebsd && \
    RUSTFLAGS="-D warnings" \
      cargo build --manifest-path mcp_bridge/Cargo.toml --release

FROM tools AS sdk
ADD .cache/sdk.tar /src/sdk
RUN make -C /src/sdk DESTDIR=/opt/ps5-payload-sdk -j"$(nproc)" install && rm -rf /src/sdk
ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk

FROM sdk AS ps5
COPY Makefile ./
COPY src ./src
COPY assets ./assets
COPY --from=rust-bridge /rust/mcp_bridge/target/x86_64-unknown-freebsd/release/libps5launcher_mcp_bridge.a \
     rust/mcp_bridge/target/x86_64-unknown-freebsd/release/libps5launcher_mcp_bridge.a
RUN make ps5

FROM tools AS unit
COPY Makefile ./
COPY src ./src
COPY assets ./assets
COPY tests ./tests
RUN make test-unit && touch /unit.ok

FROM tools AS api
COPY Makefile ./
COPY src ./src
COPY assets ./assets
COPY tests ./tests
COPY --from=rust-bridge /rust/mcp_bridge/target/release/libps5launcher_mcp_bridge.a \
     rust/mcp_bridge/target/release/libps5launcher_mcp_bridge.a
RUN make test-api && touch /api.ok

# Servidor MCP: testa o /mcp nativo (Rust ps5-mcp-core) com o cliente oficial MCP SDK
# E o pacote Python opcional (stdio + upload de payloads).
FROM tools AS mcp
RUN apt-get update && apt-get install -y --no-install-recommends python3-venv && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /venv && /venv/bin/pip install -q --no-cache-dir \
      "mcp>=2.4,<3" "httpx>=0.27" "pytest>=8" "pytest-asyncio>=0.24" "build>=1.2" "setuptools>=77"
COPY Makefile ./
COPY src ./src
COPY assets ./assets
COPY --from=rust-bridge /rust/mcp_bridge/target/release/libps5launcher_mcp_bridge.a \
     rust/mcp_bridge/target/release/libps5launcher_mcp_bridge.a
RUN make build/host
COPY mcp ./mcp
RUN /venv/bin/python -m build --wheel --no-isolation --outdir /dist mcp \
 && /venv/bin/pip install -q --no-cache-dir /dist/*.whl
RUN cd /tmp && PS5L_HOST_BINARY=/work/build/host timeout 90 /venv/bin/python /work/mcp/tests/test_mcp.py -v \
 && PS5L_HOST_BINARY=/work/build/host timeout 90 /venv/bin/pytest -v /work/mcp/tests/test_native_mcp.py

# Só entrega os arquivos se todos os testes passarem.
FROM scratch AS out
COPY --from=unit /unit.ok /build/unit.ok
COPY --from=api /api.ok /build/api.ok
COPY --from=ps5 /work/ps5launcher.elf /ps5launcher.elf
COPY --from=mcp /dist /dist
