# The ARM build's container: the port's image (port/Dockerfile, built as ct-port) with the cross tools.
#   podman build -t vo-port-arm port/arm
FROM localhost/vo-port
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends qemu-user-static lld-16 libc6-dev-armhf-cross     libgcc-12-dev-armhf-cross linux-libc-dev-armhf-cross && rm -rf /var/lib/apt/lists/* &&     ln -sf /usr/bin/ld.lld-16 /usr/local/bin/ld.lld && ln -sf /usr/lib/llvm-16/bin/llvm-nm /usr/local/bin/llvm-nm &&     ln -sf /usr/lib/llvm-16/bin/llvm-objcopy /usr/local/bin/llvm-objcopy
