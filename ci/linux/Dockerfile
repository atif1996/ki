# Linux toolchains for scripts/linux_check.py: the distro and compilers of the CI Linux jobs.
FROM ubuntu:26.04

RUN apt-get -o Acquire::Retries=5 update \
    && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=5 install -y --no-install-recommends \
        ca-certificates clang-21 clang-tools-21 g++-15 git libclang-rt-21-dev make python3 python3-pip \
    && rm -rf /var/lib/apt/lists/*

RUN pip install --break-system-packages --no-cache-dir "conan>=2.33,<3" cmake==4.4.5 ninja
