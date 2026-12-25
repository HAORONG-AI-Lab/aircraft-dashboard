FROM ubuntu:24.04

# Mirrors the GitHub Actions `cpp` job so C++ warnings that only show up with
# GCC + glibc (e.g. -Wunused-result) are caught locally before pushing.
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake g++-14 libmosquitto-dev make \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /src
