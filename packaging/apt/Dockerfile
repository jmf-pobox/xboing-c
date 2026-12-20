# Ubuntu 22.04 is the oldest LTS in standard support until May 2027.
FROM ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f AS build
WORKDIR /src
COPY debian/control debian/control
RUN apt-get -o APT::Update::Error-Mode=any update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential fakeroot debhelper cmake pkg-config libcmocka-dev \
        libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev libsdl2-ttf-dev \
        xvfb xauth && dpkg-checkbuilddeps
COPY . .
RUN DEB_BUILD_OPTIONS=parallel=4 dpkg-buildpackage -us -uc -b && \
    mkdir /out && cp "/$(bash packaging/apt/deb-name.sh)" /out/

FROM scratch
COPY --from=build /out/ /
USER 65534:65534
