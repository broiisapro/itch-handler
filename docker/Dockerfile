# Builds one program of this project for Linux and puts it in an image with nothing else but the C++
# runtime.
#
#   docker build -f docker/Dockerfile --build-arg PROGRAM=moldpub -t itch-moldpub .

FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates clang cmake curl git make ninja-build pkg-config python3 tar unzip zip \
    && rm -rf /var/lib/apt/lists/*
ENV CC=clang CXX=clang++
WORKDIR /itch

# The packages change less often than the code, so they get a layer of their own.
COPY scripts/bootstrap_vcpkg.sh scripts/
COPY vcpkg.json ./
RUN ./scripts/bootstrap_vcpkg.sh \
    && ./vcpkg/vcpkg install --x-install-root=build/release/vcpkg_installed

COPY . .
ARG PROGRAM=moldpub
RUN cmake --preset release -DBUILD_TESTING=OFF \
    && cmake --build --preset release --target "$PROGRAM" \
    && strip "build/release/$PROGRAM" && cp "build/release/$PROGRAM" /program

FROM gcr.io/distroless/cc-debian13:nonroot@sha256:147226966a55b5d45e282d5c504872f2b0abcc2ef2a3a7eba44f8e175f872bdd
COPY --from=build /program /program
ENTRYPOINT ["/program"]
