FROM debian:trixie-slim
RUN dpkg --add-architecture i386 && apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends wine wine64 wine32:i386 xvfb xauth mesa-vulkan-drivers mesa-vulkan-drivers:i386 libgl1:i386 libgl1 libgl1-mesa-dri libgl1-mesa-dri:i386 && rm -rf /var/lib/apt/lists/*
# create the Wine prefix once; -w waits until it is really finished
ENV WINEPREFIX=/wp WINEDEBUG=-all
RUN xvfb-run -a sh -c "wineboot -i; wineserver -w" && test -f /wp/drive_c/windows/syswow64/kernel32.dll
