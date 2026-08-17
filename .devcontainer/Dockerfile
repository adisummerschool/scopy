# Development image for the summer-practice exercise.
#
# The base image is the one Scopy's Ubuntu CI builds in: Qt 5.15.2 under
# /opt/Qt, and libiio, libm2k, gnuradio, qwt, KDDockWidgets, KArchive, spdlog
# and iio-emu already built and installed under /usr/local. Nothing here
# rebuilds any of that - this file only adds what an interactive session needs
# on top of a machine that can already compile Scopy.
FROM cristianbindea/scopy2-ubuntu24:latest

SHELL ["/bin/bash", "-c"]
ENV PATH="/opt/Qt/5.15.2/gcc_64/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

# gdb and clangd are the two things the CI image has no reason to carry.
RUN apt-get update && apt-get install -y --no-install-recommends gdb clangd && rm -rf /var/lib/apt/lists/* && ldconfig

# The base image's own user is "runner" at 1001, and 1000 is taken by Ubuntu's
# stock "ubuntu" account. Move ubuntu out of the way and put runner at 1000, so
# that on the common Linux/WSL laptop - where the first human account is also
# 1000 - files created in the bind-mounted workspace come out owned by the
# student on the host, with no chowning after the fact. A laptop whose user is
# not 1000 is handled by "updateRemoteUserUID" in devcontainer.json instead.
#
# runner's shell is /bin/sh in the base image; give it bash so the integrated
# terminal has history and completion.
RUN usermod -u 1500 ubuntu && groupmod -g 1500 ubuntu && \
    usermod -u 1000 runner && groupmod -g 1000 runner && \
    usermod -s /bin/bash runner && \
    chown -R 1000:1000 /home/runner

USER runner
WORKDIR /home/runner
CMD ["sleep", "infinity"]
